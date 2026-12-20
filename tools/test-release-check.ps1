<#
.SYNOPSIS
  Checks that package-release.ps1 -VerifyOnly accepts a fresh extraction and refuses player data, logs and game
  files. Scratch folders only; nothing is built, launched or published.
#>
$ErrorActionPreference = 'Stop'
$ReleaseCheck = Join-Path $PSScriptRoot 'package-release.ps1'
. (Join-Path $PSScriptRoot 'build-common.ps1')
. (Join-Path $PSScriptRoot 'rexruntime-patch.ps1')
$RuntimeFiles = @(Get-RexglueStagedNames 'Release' (Get-RexglueLayout (Split-Path $PSScriptRoot -Parent) 'Release'))
$StageRoot = Join-Path ([IO.Path]::GetTempPath()) 'crackdown_release_check'
$Cases = [ordered]@{
    'fresh extraction' = $null
    'empty user_data'  = 'user_data\'
    'save data'        = 'user_data\4D5307DC\profile.bin'
    'settings'         = 'user_data\settings.toml'
    'cache'            = 'cache\shaders\a.bin'
    'log'              = 'logs\crackdown_001.log'
    'game file'        = 'game\Default.xex'
    'disc image'       = 'DVD.iso'
    'stray executable' = 'Default.xex'
    'updater workspace' = 'trg-update-1234-5678\job.txt'
    'update patch'     = 'Default.xexp'
    'second executable' = 'crackdown_tu6.exe'
    'save snapshots'   = 'save-versions\base\'
    'update strings'   = 'Local\en-US\GameStrings_DLC.str'
    'installed update' = 'user_data\title_update\4D5307DC\Default.xexp'
    'installed DLC'    = 'user_data\0000000000000000\4D5307DC\00000002\AA10729E62721B4EAF674486684E31CD9B94AC4F\Digest2.txt'
    'DLC header'       = 'AA10729E62721B4EAF674486684E31CD9B94AC4F.header'
    'updater pdb'      = 'trg-updater.pdb'
    'debug file'       = 'trg-updater.debug'
    'renderdoc'        = 'renderdoc.dll'
    'vulkan layer'     = 'VkLayer_test.json'
    'vulkan loader'    = 'vulkan-1.dll'
}
$failures = 0
try {
    foreach ($case in $Cases.Keys) {
        $stage = Join-Path $StageRoot ($case -replace '\W', '_')
        New-Item -ItemType Directory -Force (Join-Path $stage 'licenses'), (Join-Path $stage 'glyphs'),
            (Join-Path $stage 'fonts'), (Join-Path $stage 'assets\launcher') | Out-Null
        foreach ($leaf in @('crackdown.exe', 'trg-updater.exe') + $RuntimeFiles + @('crackdown.toml',
            'README.txt', 'LICENSE', 'licenses\ReXGlue-LICENSE.txt', 'licenses\THIRD-PARTY-LICENSES.txt',
            'glyphs\button_glyphs.dds', 'glyphs\button_glyphs.toml', 'assets\launcher\header-art.png',
            'assets\launcher\sponsor-heart.png', 'fonts\LiberationSans-Regular.ttf', 'fonts\LICENSE-LiberationSans.txt',
            'fonts\NotoSansCJKjp-Regular-Subset.otf', 'fonts\LICENSE-NotoSansCJK.txt')) {
            Set-Content -LiteralPath (Join-Path $stage $leaf) -Value 'placeholder'
        }
        $extra = $Cases[$case]
        if ($extra) {
            $target = Join-Path $stage $extra
            if ($extra.EndsWith('\')) {
                New-Item -ItemType Directory -Force $target | Out-Null
            } else {
                New-Item -ItemType Directory -Force (Split-Path $target) | Out-Null
                Set-Content -LiteralPath $target -Value 'placeholder'
            }
        }
        $global:LASTEXITCODE = 0
        & $ReleaseCheck -VerifyOnly $stage -SkipBinaryChecks *> $null
        $accepted = $LASTEXITCODE -eq 0
        if ($accepted -ne ($null -eq $extra)) {
            Write-Host "  FAIL $case"
            $failures++
        }
    }
} finally {
    Remove-Item -LiteralPath $StageRoot -Recurse -Force -ErrorAction SilentlyContinue
}
Write-Host "$($Cases.Count) release check cases, $failures failures"
if ($failures) { throw 'Release check tests failed' }
$global:LASTEXITCODE = 0
