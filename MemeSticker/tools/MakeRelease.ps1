#============================================================
# MakeRelease — ビルドの出力から、配る zip を作る
#
#   x64\<構成>\ から、配布物だけを release\MemeSticker\ に写して zip にする。
#   ユーザーの物（user\）と開発の物（pdb・lib・テスト）は入れない。
#   ユーザーの物は全部 user\ にあるので、ここを除けば著作権のある画像や自分の設定は混ざらない。
#   前の版の置き場所（プラグインのフォルダの stickers\ や saves\ など）に残っている物も、念のため除く。
#
#   zip の中に release.json（基盤の版・入っているプラグインと版）を入れる。
#   ランチャーの「更新」は、これを見て「何が何に変わるか」を見せる。
#
#   使い方：MakeRelease.bat をダブルクリック（Release のビルドを使う）
#           powershell -ExecutionPolicy Bypass -File tools\MakeRelease.ps1 -Config Debug
#   出来る物：release\MemeSticker_<版>.zip
#============================================================
param(
	[string]$Config = "Release"
)
$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $PSScriptRoot          # MemeSticker\（.slnx のある所）
$src = Join-Path $root "x64\$Config"
if (-not (Test-Path (Join-Path $src "MemeSticker.exe"))) {
	Write-Host "x64\$Config\MemeSticker.exe がありません。先に $Config でビルドしてください。" -ForegroundColor Red
	exit 1
}

# 基盤の版は AppVersion.h の1か所から読む（版を2か所に書かない）
$verText = Get-Content (Join-Path $root "host\Core\AppVersion.h") -Raw -Encoding UTF8
function VersionPart([string]$name) {
	if ($verText -match "$name\s*=\s*(\d+)") { return $Matches[1] }
	throw "AppVersion.h に $name が見つかりません"
}
$version = "{0}.{1}.{2}" -f (VersionPart "kAppVersionMajor"), (VersionPart "kAppVersionMinor"), (VersionPart "kAppVersionPatch")

$outRoot = Join-Path $root "release"
$stage = Join-Path $outRoot "MemeSticker"
$zip = Join-Path $outRoot "MemeSticker_$version.zip"
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Path $stage -Force | Out-Null

# 入れない物
#   フォルダ：ユーザーの物（user・前の版の config・引き継ぎの backup）、更新の途中の物、
#             前の版でプラグインのフォルダに置いていた保存データ
#   ファイル：開発の物、前の版の保存データ
$excludeDirs = @(
	"user", "config", "backup", "_update_new", "_update_old",
	"stickers", "layouts", "exports", "imported", "saves"
)
$excludeFiles = @(
	"*.pdb", "*.lib", "*.exp", "*.ilk", "*.iobj", "*.ipdb",
	"MemeSticker_Tests.exe", "gtest*.*",
	"state.json", "presets.json", "settings.json", "save.json", "best.bin", "best.bin.*", "best.txt"
)
# /XD に名前だけを渡すと、どの深さのその名前のフォルダも除く
robocopy $src $stage /E /XD $excludeDirs /XF $excludeFiles /NFL /NDL /NJH /NJS /NP | Out-Null
if ($LASTEXITCODE -ge 8) { Write-Host "写せませんでした（robocopy $LASTEXITCODE）" -ForegroundColor Red; exit 1 }

# release.json：基盤の版と、入っているプラグイン（name と version）。
# 名前は英数字の ID なので、手で組み立てても崩れない（ConvertTo-Json は版によって書き方が揺れるので使わない）
$plugins = @()
Get-ChildItem (Join-Path $stage "plugins") -Directory | ForEach-Object {
	$pj = Join-Path $_.FullName "plugin.json"
	if (Test-Path $pj) {
		$j = Get-Content $pj -Raw -Encoding UTF8 | ConvertFrom-Json
		$plugins += ('    {{ "name": "{0}", "version": "{1}" }}' -f $j.name, $j.version)
	}
}
$sdk = "{0}.{1}" -f (VersionPart "kAppVersionMajor"), (VersionPart "kAppVersionMinor")
$json = "{`r`n  ""app"": ""MemeSticker"",`r`n  ""version"": ""$version"",`r`n  ""sdk"": ""$sdk"",`r`n  ""plugins"": [`r`n" + ($plugins -join ",`r`n") + "`r`n  ]`r`n}`r`n"
[System.IO.File]::WriteAllText((Join-Path $stage "release.json"), $json, (New-Object System.Text.UTF8Encoding $false))

# zip（中は MemeSticker\ 1つ。名前は UTF-8、区切りは /）
Add-Type -AssemblyName System.IO.Compression.FileSystem
if (Test-Path $zip) { Remove-Item $zip -Force }
[System.IO.Compression.ZipFile]::CreateFromDirectory($stage, $zip,
	[System.IO.Compression.CompressionLevel]::Optimal, $true, [System.Text.Encoding]::UTF8)

$size = [math]::Round((Get-Item $zip).Length / 1MB, 1)
Write-Host ""
Write-Host "出来ました：release\MemeSticker_$version.zip（$size MB）" -ForegroundColor Green
Write-Host "  プラグイン $($plugins.Count) 個。user\ と開発の物は入っていません。"
