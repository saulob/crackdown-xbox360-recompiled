#!/usr/bin/env python3
"""The Online wording that replaces "Xbox Live" in the game's own menus, and the Local Network (LAN) wording that replaces
System Link, for the languages whose own text folders the game ships.

Brazilian Portuguese is not here: its wording is in localization/pt-BR (scenes.tsv, game_strings.tsv, dlc_scenes.tsv).
`keys` names the record each text replaces: an IDS_ string of GameStrings.str, or `<scene>.xus|<element path>.Text` of a
scene string table.

    online_names.py generate     writes src/localization/online_names_table.inc from the texts below
    online_names.py check        exits 1 when that file is not what generate would write, or a text uses a glyph the
                                 language's own tables lack (needs the game files, game/assets by default)
"""
import argparse
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
TABLE = REPO / 'src' / 'localization' / 'online_names_table.inc'
KEYS = {
 'A': 'IDS_XUIFE_LIVE_SIGNIN_FAILED', 'D': 'IDS_XUIFE_BANNED_MESSAGE',
 'B': 'IDS_XUIFE_SIGNIN_CHANGED_INTO_LIVE', 'C': 'IDS_XUIFE_SIGNIN_CHANGED_OUT_OF_LIVE',
 'E': 'IDS_XUIFE_NETWORK_ERROR_CONNECTION_TO_LIVE_FATAL', 'F': 'IDS_XUIFE_NETWORK_ERROR_CONNECTION_TO_LIVE_NON_FATAL',
 'G': 'IDS_XUIFE_MATCHMAKING_QUIT_GAME_FIRST', 'H': 'IDS_XUIFE_SCREEN_MATCHMAKING_GAME_OPTIONS_LIVE',
 'I': 'IDS_HELP_OPTIONS_LIVE', 'J': 'IDS_LIVE',
 'S1': 'hostCriteria.xus|hostPreferences.pageTitle.Text',
 'S5': 'matchCriteria2.xus|matchPreferences.pageTitle.Text',
 'S2': 'join-inviteSettingsPopUp.xus|join-inviteSettingsPopUp.JoinPlayerButton.Text',
 'S3': 'join-inviteSettingsPopUp.xus|join-inviteSettingsPopUp.invitePlayerButton.Text',
 'S4': 'liveSettingPopUp.xus|firstTimeLiveSettingsPopUp.pageTitle.Text',
 'S6': 'menuHud_3.xus|Menu.Menu.Tab1.liveSetup.Text',
 'S7': 'sessionOptions2.xus|sessionOptions.pageTitle.Text',
 'N1': 'IDS_SYSTEM_LINK', 'N2': 'IDS_XUIFE_SCREEN_MATCHMAKING_GAME_OPTIONS_SYSTEM_LINK', 'N3': 'IDS_HELP_JOIN_INVITE_SYSLINK',
 'N4': 'join-inviteSettingsPopUp.xus|join-inviteSettingsPopUp.host_joinSystemLink.Text',
 'N5': 'SystemLinkHostJoin.xus|systemLinkHostJoin.pageTitle.Text',
 'N6': 'Matchmaking\\Arena Game Options.xus|Matchmaking - Arena Game Options.Connection.ItemsText',
}
def lang(a, b, c, e, f, g, h, i, s1, s2, s3, s4, s6, d=None):
    return {'A': a, 'D': d if d is not None else a, 'B': b, 'C': c, 'E': e, 'F': f, 'G': g, 'H': h, 'J': h, 'I': i,
            'S1': s1, 'S5': s1, 'S2': s2, 'S3': s3, 'S4': s4, 'S6': s6, 'S7': s6}
L = {}
L['en-US'] = lang('Could not connect to online play.\nOnline features will be disabled.', 'Connected to online play',
  'Disconnected from online play\nOnline features disabled', 'Online connection lost. Game has been terminated.',
  'Online connection lost. Online features will be disabled or maybe the game will crash ...',
  'Game in progress.\nQuit current game to start an online session.', 'Online', 'Choose online session preferences',
  'Online Match Preferences', 'Join an Online Game', 'Host an Online Game', 'Online Default Settings', 'Online Settings')
L['de-DE'] = lang('Online-Verbindung fehlgeschlagen.\nOnline-Funktionen werden deaktiviert.', 'Online verbunden',
  'Online-Verbindung getrennt\nOnline-Funktionen deaktiviert', 'Online-Verbindung unterbrochen. Das Spiel wurde beendet.',
  'Online-Verbindung unterbrochen. Online-Funktionen werden deaktiviert oder das Spiel stürzt ab ...',
  'Spiel läuft.\nBeenden Sie das aktuelle Spiel, um eine Online-Sitzung zu starten.', 'Online',
  'Online-Sitzungseinstellungen wählen', 'Online-Spielpräferenzen', 'Online-Spiel beitreten', 'Online-Spiel hosten',
  'Online-Standardeinstellungen', 'Online-Einstellungen')
es = lang('No se ha podido conectar en línea.\nLas funciones en línea quedarán desactivadas.', 'Te has conectado en línea.',
  'Te has desconectado.\nFunciones en línea desactivadas.', 'Se ha perdido la conexión en línea. Partida finalizada.',
  'Se ha perdido la conexión en línea. Las funciones en línea serán desactivadas o puede que el juego se bloquee...',
  'Partida en curso.\nSal de la partida actual para iniciar una sesión en línea.', 'En línea',
  'Elige las preferencias de partida en línea.', 'Preferencias de la partida en línea', 'Unirse a una partida en línea',
  'Hospedar una partida en línea', 'Configuración predeterminada en línea', 'Configuración en línea')
L['es-ES'] = es
L['es-LA'] = es
L['fr-FR'] = lang('Connexion en ligne impossible.\nLes fonctionnalités en ligne vont être désactivées.', 'Connecté en ligne',
  'Déconnecté\nFonctionnalités en ligne désactivées', 'Connexion en ligne interrompue. Partie terminée.',
  "Connexion en ligne interrompue. Les fonctionnalités en ligne vont être désactivées et le jeu risque de s'arrêter...",
  'Partie en cours.\nQuitter la partie en cours pour démarrer une session en ligne.', 'En ligne',
  'Choix des paramètres de session en ligne', 'Préférences de partie en ligne', 'Rejoindre une partie en ligne',
  'Héberger une partie en ligne', 'Paramètres en ligne par défaut', 'Paramètres en ligne')
L['it-IT'] = lang('Connessione online fallita.\nFunzionalità online disattivate.', 'Connesso online',
  'Disconnesso\nFunzionalità online disattivate', 'Connessione online interrotta. La partita è stata terminata.',
  'La tua connessione online è stata persa. Le funzionalità online verranno disattivate e il gioco potrebbe bloccarsi...',
  'Partita in corso.\nEsci dalla partita per iniziare una sessione online', 'Online',
  'Scegli le preferenze della sessione online', 'Preferenze partita online', 'Partecipa a una partita online',
  'Ospita una partita online', 'Impostazioni predefinite online', 'Impostazioni online')
cs = lang('Připojení online se nezdařilo.\nOnline funkce nebudou k dispozici.', 'Připojeno online',
  'Odpojeno\nOnline funkce jsou vypnuté', 'Online spojení se přerušilo. Hra bude ukončena.',
  'Online spojení se přerušilo. Online funkce budou nepřístupné a může dojít k havárii hry...',
  'Hra běží.\nUkončete ji a začněte online hru.', 'Online', 'Nastavení vlastností online hry',
  'Nastavení online zápasu', 'Připojit se k online hře', 'Hostovat online hru', 'Standardní online nastavení',
  'Online nastavení')
L['cs-CZ'] = cs
L['sk-SK'] = cs
L['hu-HU'] = lang('Az online kapcsolódás sikertelen.\nAz online funkciók nem lesznek elérhetőek.', 'Online kapcsolódtál',
  'Kijelentkeztél az online módból\nAz online funkciók nem lesznek elérhetőek',
  'Az online kapcsolat megszakadt. A játék befejeződött.',
  'Megszakadt az online kapcsolat. Az online funkciók nem lesznek elérhetőek, elképzelhető, hogy a játékban hibajelenség fog fellépni',
  'Játék folyamatban\nOnline játék indításához abba kell hagyni a jelenlegit.', 'Online',
  'Állítsd be az online játékmód jellemzőit', 'Online játszma beállításai', 'Csatlakozás online játszmához',
  'Saját online játék indítása', 'Online alapbeállítások', 'Online beállítások')
L['pl-PL'] = lang('Nie udało się połączyć online.\nFunkcje online będą niedostępne.', 'Połączono online',
  'Rozłączono\nFunkcje online wyłączone', 'Utracono połączenie online. Gra zakończona.',
  'Utracono połączenie online. Funkcje online zostaną wyłączone, a gra może zostać przerwana…',
  'Trwa rozgrywka.\nZakończ trwającą grę, aby rozpocząć sesję online.', 'Online', 'Wybierz ustawienia sesji online',
  'Ustawienia rozgrywki online', 'Dołącz do gry online', 'Utwórz grę online', 'Domyślne ustawienia online',
  'Ustawienia online')
L['ja-JP'] = lang('オンラインに接続できませんでした\nオンライン機能はご利用できません', 'オンラインに接続しました',
  'オンラインから切断しました\nオンライン機能はご利用できません', 'オンライン接続が切れました。ゲームは終了しました',
  'オンライン接続が切れました。オンライン機能はご利用できません。ゲームが終了することもあります...',
  'ゲームは既に始まっています\nオンライン セッションを開始する前に現在のゲームを終了してください', 'オンライン',
  '\nオンライン関連のオプションを設定します', 'オンライン マッチ オプション', 'オンライン ゲームに参加',
  'オンライン ゲームの作成', 'オンラインの初期設定', 'オンラインの設定')
L['ko-KR'] = lang('온라인에 연결하지 못했습니다.\n온라인 기능을 사용할 수 없습니다.', '온라인 연결됨',
  '온라인 연결 해제\n온라인 기능을 사용할 수 없습니다.', '온라인 연결이 끊어져 게임이 종료되었습니다.',
  '온라인 연결이 끊어졌습니다. 온라인 기능이 작동하지 않거나 게임이 멈출 수 있습니다.',
  '게임이 진행 중입니다.\n온라인 세션을 시작하려면 현재 게임을 종료하십시오.', '온라인',
  '온라인 세션 기본 설정을 선택합니다.', '온라인 매치 설정', '온라인 게임 참가', '온라인 게임 호스트',
  '온라인 기본 설정', '온라인 설정')
L['zh-TW'] = lang('線上連線失敗\n無法使用線上功能', '已連線', '已中斷連線\n已停用線上功能',
  '線上連線已中斷。遊戲已結束。', '線上連線已中斷。停用線上功能，且遊戲可能已毀損。',
  '遊戲進行中\n結束目前遊戲，並開始線上遊戲', '線上', '線上連線遊戲的相關設定', '線上配對設定', '加入線上遊戲',
  '主持線上遊戲', '線上預設設定', '線上設定')


# Local Network (LAN): the label, its upper-case option, the help line, the host/join button, its screen's title, and the
# connection list of Arena Game Options, whose second item stays the game's. Upper case is not used where the language's
# own tables lack the capital letters.
def lan(language, label, option, help_text, button, title, live_item):
    L[language].update({'N1': label, 'N2': option, 'N3': help_text, 'N4': button, 'N5': title,
                        'N6': option + '\r\n' + live_item + '\r\n'})


lan('en-US', 'Local Network (LAN)', 'LOCAL NETWORK (LAN)', 'Play a game over your local network (LAN)',
    'Host/Join Local Network Game', 'Host/Join Local Network Game', 'LIVE')
lan('de-DE', 'Lokales Netzwerk (LAN)', 'LOKALES NETZWERK (LAN)', 'Spiel über das lokale Netzwerk (LAN) spielen',
    'LAN-Spiel hosten/beitreten', 'LAN-Spiel hosten/beitreten', 'LIVE')
for es_language in ('es-ES', 'es-LA'):
    lan(es_language, 'Red local (LAN)', 'RED LOCAL (LAN)', 'Jugar una partida en tu red local (LAN).',
        'Hospedar/Unirse partida en red local', 'Hosp./Unir. partida en red local', 'XBOX LIVE')
lan('fr-FR', 'Réseau local (LAN)', 'RÉSEAU LOCAL (LAN)', 'Jouer sur votre réseau local (LAN)',
    'Héb./Rjdre partie en réseau local', 'Héb./Rjdre partie réseau local', 'LIVE')
lan('it-IT', 'Rete locale (LAN)', 'RETE LOCALE (LAN)', 'Gioca una partita sulla tua rete locale (LAN)',
    'Ospita/Partecipa partita in LAN', 'Ospita/Partecipa partita in LAN', 'LIVE')
for cs_language in ('cs-CZ', 'sk-SK'):
    lan(cs_language, 'Místní síť (LAN)', 'Místní síť (LAN)', 'Hrát hru přes místní síť (LAN)',
        'Hostovat/připojit hru - místní síť', 'Hostovat/připojit hru - místní síť', 'LIVE')
lan('hu-HU', 'Helyi hálózat (LAN)', 'HELYI HÁLÓZAT (LAN)', 'Játék helyi hálózaton (LAN) keresztül',
    'LAN játék létrehozás/csatlakozás', 'LAN játék létrehozás/csatlakozás', 'LIVE')
lan('pl-PL', 'Sieć lokalna (LAN)', 'SIEĆ LOKALNA (LAN)', 'Zagraj przez sieć lokalną (LAN)',
    'Utwórz/dołącz do gry w sieci LAN', 'Utwórz/dołącz do gry w sieci LAN', 'AKTYWNE')
lan('ja-JP', 'ローカル ネットワーク (LAN)', 'ローカル ネットワーク (LAN)', 'ローカル ネットワーク (LAN) でゲームをプレイします',
    'LAN ゲームの作成 / 参加', 'LAN ゲームの作成 / 参加', 'Xbox Live')
lan('ko-KR', '근거리 네트워크(LAN)', '근거리 네트워크(LAN)', '근거리 네트워크(LAN)로 게임을 연결합니다.',
    'LAN 게임 호스트/참가', 'LAN 게임 호스트 / 참가', 'Xbox Live')
lan('zh-TW', '區域網路 (LAN)', '區域網路 (LAN)', '透過區域網路 (LAN) 進行遊戲', '主持/加入區域網路遊戲',
    '主持 / 加入區域網路遊戲', 'LIVE')


def escape(text):
    out = []
    for ch in text:
        if ch == '\n':
            out.append('\\n')
        elif ch == '\r':
            out.append('\\r')
        elif ch in '"\\':
            out.append('\\' + ch)
        elif ch.isascii() and ch.isprintable():
            out.append(ch)
        else:
            out.append('\\u%04x' % ord(ch))
    return ''.join(out)


def table_text():
    lines = ['// Generated by tools/localization/online_names.py; edit that file and run it with `generate`.']
    for language in sorted(L):
        for letter in KEYS:
            if letter not in L[language]:
                raise SystemExit('%s has no text for %s' % (language, KEYS[letter]))
            lines.append('{"%s", "%s", u"%s"},' % (language, escape(KEYS[letter]), escape(L[language][letter])))
    return '\n'.join(lines) + '\n'


def glyph_problems(game):
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import crackdown_text as ct
    problems = []
    for language, rows in L.items():
        strings = ct.read_str((game / 'Local' / language / 'GameStrings.str').read_bytes())
        chars = set(''.join(strings.strings))
        _, files = ct.read_xzp((game / 'Local' / language / 'XUIFrontEnd' / 'Scene.xzp').read_bytes())
        for name, data in files:
            if name.lower().endswith('.xus'):
                for _, value in ct.read_xus(data)[1]:
                    chars |= set(value)
        for letter, text in rows.items():
            missing = sorted(set(text) - chars - {'\n'})
            if missing:
                problems.append('%s %s lacks glyphs %s' % (language, KEYS[letter], missing))
    return problems


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('command', choices=('generate', 'check'))
    parser.add_argument('--game', type=Path, default=REPO / 'game' / 'assets')
    args = parser.parse_args()
    text = table_text()
    if args.command == 'generate':
        TABLE.write_text(text, encoding='utf-8', newline='\n')
        print('wrote', TABLE)
        return 0
    problems = [] if TABLE.read_text(encoding='utf-8') == text else [str(TABLE) + ' is out of date']
    if args.game.is_dir():
        problems += glyph_problems(args.game)
    for problem in problems:
        print(problem)
    return 1 if problems else 0


if __name__ == '__main__':
    sys.exit(main())
