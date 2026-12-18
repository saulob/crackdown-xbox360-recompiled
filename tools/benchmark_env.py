#!/usr/bin/env python3
"""The conditions of a benchmark run on Linux: the build identity and the record written beside each CSV.

Counterpart of tools/_benchmark_env.ps1; the record has the fields tools/sdk-benchmark-compare.ps1 reads.

  benchmark_env.py identity <ninja file> [Release]
  benchmark_env.py record --out FILE --csv FILE [--xml FILE] --sdk-version V --sdk-commit C --series S --affinity TEXT
                          --affinity-reason TEXT [--ninja FILE] [--filter F] [--repeat N] [--started ISO] [--tree DIR]
Standard library only.
"""
import argparse
import datetime
import hashlib
import json
import os
import re
import socket
import sys

OPTIMIZATION = re.compile(r'^(-O[0-3sgz]?|-DNDEBUG|-g|-march=\S+|-mtune=\S+|-ffp-model=\S+|-flto\S*|-fsanitize\S*|-fno-omit-frame-pointer|-fprofile\S*)$')
INSTRUMENTATION = re.compile(r'^-D(TRACY_ENABLE|REXGLUE_ENABLE_PROFILING|REXGLUE_ENABLE_PERF_COUNTERS|REXGLUE_ENABLE_SANITIZERS|_DEBUG)(=|$)')
COPY_DEFINITIONS = re.compile(r'^-D(REX_BUILDING_\w+|STB_IMAGE_STATIC)$')
HEADER = re.compile(r'^build (?P<out>\S+): CXX_COMPILER__(?P<target>.+?)_unscanned_(?P<config>\w+) (?P<source>\S+)')


def normalize_flags(flags):
    flags = re.sub(r'-ffile-prefix-map=\S+', '', flags)
    flags = re.sub(r'-Xclang -include-pch -Xclang \S+', '', flags)
    flags = re.sub(r'-Xclang -include -Xclang \S+', '', flags)
    flags = re.sub(r'-fprofile-use=\S*[/\\]([^/\\\s]+)', r'-fprofile-use=\1', flags)
    return ' '.join(flags.split())


def read_commands(lines, config):
    commands, current = [], None
    for line in lines:
        line = line.rstrip('\r\n')
        match = HEADER.match(line)
        if match:
            current = None
            if match['config'] != config or match['out'].endswith('.pch'):
                continue
            current = {'target': match['target'], 'source': match['source'], 'flags': '', 'defines': ''}
            commands.append(current)
        elif line.startswith('build '):
            current = None
        elif current is not None and line.startswith('  FLAGS = '):
            current['flags'] = normalize_flags(line[len('  FLAGS = '):])
        elif current is not None and line.startswith('  DEFINES = '):
            current['defines'] = ' '.join(line[len('  DEFINES = '):].split())
        elif not line:
            current = None
    return commands


def flag_difference(original, copy):
    before, after = original.split(), copy.split()
    changes = ['+' + t for t in after if t not in before] + ['-' + t for t in before if t not in after]
    return ' '.join(changes) if changes else 'same flags in another order'


def identity(lines, config='Release'):
    commands = read_commands(lines, config)
    problems = []
    if not commands:
        problems.append('no compile commands for %s were found' % config)
    tokens = sorted({t for c in commands for t in c['flags'].split() if OPTIMIZATION.match(t)})
    everything = [t for c in commands if c['target'] != 'TracyClient' for t in c['flags'].split() + c['defines'].split()]
    instrumentation = sorted({t for t in everything if INSTRUMENTATION.match(t) or t.startswith('-fsanitize')})
    specialized = sorted({c['target'] for c in commands if re.search(r'-flto|-fprofile-use', c['flags'])})
    distinct = sorted({'%s|%s|%s' % (c['target'], c['flags'], c['defines']) for c in commands})
    digest = hashlib.sha256('\n'.join(distinct).encode('utf-8')).hexdigest()[:12].upper()
    by_target = {}
    for c in commands:
        by_target.setdefault(c['target'], {})[c['source']] = c
    copies = 0
    for target in sorted(t for t in by_target if t.endswith('-monolithic')):
        original = target[:-len('-monolithic')]
        if original not in by_target:
            problems.append('%s has no original %s in the build' % (target, original))
            continue
        copies += 1
        for source, copy in by_target[target].items():
            name = os.path.basename(source)
            base = by_target[original].get(source)
            if base is None:
                problems.append('%s compiles %s, which %s does not' % (target, name, original))
            elif copy['flags'] != base['flags']:
                problems.append('%s compiles %s with other flags than %s (%s)' % (target, name, original, flag_difference(base['flags'], copy['flags'])))
            else:
                extra = [d for d in copy['defines'].split() if d not in base['defines'].split()]
                lost = [d for d in base['defines'].split() if d not in copy['defines'].split()]
                others = [d for d in extra if not COPY_DEFINITIONS.match(d)]
                if others or lost:
                    problems.append('%s compiles %s with other definitions than %s (%s)' % (target, name, original, ' '.join(others + ['-' + d for d in lost])))
        for source in by_target[original]:
            if source not in by_target[target] and 'rexui' not in target:
                problems.append('%s does not compile %s, which %s does' % (target, os.path.basename(source), original))
    return {
        'config': config, 'optimization': ' '.join(tokens), 'flags_hash': digest, 'instrumentation': ' '.join(instrumentation),
        'lto_or_pgo_targets': ' '.join(specialized), 'commands': len(commands), 'targets': len(by_target), 'copies': copies,
        'equivalent': not problems, 'problems': problems,
    }


def read_text(path, default=''):
    try:
        with open(path, encoding='utf-8', errors='replace') as handle:
            return handle.read().strip()
    except OSError:
        return default


def cpu_name():
    for line in read_text('/proc/cpuinfo').splitlines():
        if line.startswith('model name'):
            return ' '.join(line.split(':', 1)[1].split())
    return 'unknown'


def topology():
    performance = read_text('/sys/devices/cpu_core/cpus')
    efficient = read_text('/sys/devices/cpu_atom/cpus')
    if performance and efficient:
        return 'performance cpus %s; efficient cpus %s' % (performance, efficient)
    return '%d logical cpus of one kind' % (os.cpu_count() or 0)


def busy_processes():
    """The programs using the most processor in a second, as 'name N%' with N a share of one logical processor."""
    def snapshot():
        result = {}
        for entry in os.listdir('/proc'):
            if not entry.isdigit():
                continue
            try:
                stat = read_text('/proc/%s/stat' % entry)
                name = stat[stat.index('(') + 1:stat.rindex(')')]
                fields = stat[stat.rindex(')') + 2:].split()
                result[int(entry)] = (name, int(fields[11]) + int(fields[12]))
            except (OSError, ValueError, IndexError):
                continue
        return result
    import time
    first = snapshot()
    time.sleep(1.0)
    second = snapshot()
    ticks = os.sysconf('SC_CLK_TCK')
    own = os.getpid()
    busy = []
    for pid, (name, used) in second.items():
        if pid == own or pid not in first:
            continue
        percent = round((used - first[pid][1]) * 100.0 / ticks)
        if percent >= 2:
            busy.append((percent, '%s %d%%' % (name, percent)))
    return [text for _, text in sorted(busy, reverse=True)[:5]]


def load_percent():
    try:
        return min(100, round(float(read_text('/proc/loadavg').split()[0]) * 100 / (os.cpu_count() or 1)))
    except (ValueError, IndexError):
        return -1


def record(arguments):
    ident = {}
    if arguments.ninja and os.path.isfile(arguments.ninja):
        with open(arguments.ninja, encoding='utf-8', errors='replace') as handle:
            ident = identity(handle.readlines())
    seed, samples, compiler = '', 0, ''
    if arguments.xml and os.path.isfile(arguments.xml):
        match = re.search(r'rng-seed="(\d+)"', read_text(arguments.xml)[:600])
        seed = match.group(1) if match else ''
    if os.path.isfile(arguments.csv):
        rows = read_text(arguments.csv).splitlines()
        if len(rows) > 1:
            head = [h.strip() for h in rows[0].split(',')]
            body = re.findall(r'"(?:[^"]|"")*"|[^,]*', rows[1])[::2]
            if 'samples' in head and head.index('samples') < len(body):
                samples = int(body[head.index('samples')] or 0)
            if 'compiler' in head and head.index('compiler') < len(body):
                compiler = body[head.index('compiler')].strip('"')
    governor = read_text('/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor', 'unknown')
    out = {
        'schema': 1, 'started_utc': arguments.started, 'finished_utc': datetime.datetime.utcnow().strftime('%Y-%m-%dT%H:%M:%SZ'),
        'host': socket.gethostname(), 'os': ' '.join(os.uname()[:1] + os.uname()[2:3]), 'cpu': cpu_name(), 'logical_cores': os.cpu_count() or 0,
        'topology': topology(), 'affinity': arguments.affinity, 'affinity_reason': arguments.affinity_reason, 'priority': 'normal',
        'power_plan': 'governor ' + governor, 'load_percent_start': load_percent(), 'busy_processes_start': busy_processes(),
        'sdk_version': arguments.sdk_version, 'sdk_commit': arguments.sdk_commit, 'patch_fingerprint': arguments.series, 'config': 'Release',
        'optimization': ident.get('optimization', ''), 'flags_hash': ident.get('flags_hash', ''), 'instrumentation': ident.get('instrumentation', ''),
        'lto_or_pgo_targets': ident.get('lto_or_pgo_targets', ''), 'harness_equivalent': ident.get('equivalent'),
        'harness_problems': ident.get('problems', []), 'filter': arguments.filter, 'repeat': arguments.repeat, 'seed': seed,
        'order': 'random per run (Catch2 seed); the CSV rows follow that order', 'samples': samples, 'compiler': compiler,
        'csv': os.path.basename(arguments.csv), 'xml': os.path.basename(arguments.xml) if arguments.xml else '',
    }
    with open(arguments.out, 'w', encoding='utf-8') as handle:
        json.dump(out, handle, indent=2)
        handle.write('\n')


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest='command', required=True)
    ident = sub.add_parser('identity')
    ident.add_argument('ninja')
    ident.add_argument('config', nargs='?', default='Release')
    rec = sub.add_parser('record')
    for name in ('out', 'csv', 'sdk-version', 'sdk-commit', 'series', 'affinity', 'affinity-reason'):
        rec.add_argument('--' + name, required=True)
    rec.add_argument('--xml', default='')
    rec.add_argument('--ninja', default='')
    rec.add_argument('--filter', default='')
    rec.add_argument('--repeat', type=int, default=1)
    rec.add_argument('--started', default='')
    arguments = parser.parse_args(argv)
    if arguments.command == 'identity':
        with open(arguments.ninja, encoding='utf-8', errors='replace') as handle:
            json.dump(identity(handle.readlines(), arguments.config), sys.stdout, indent=2)
            sys.stdout.write('\n')
    else:
        record(arguments)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
