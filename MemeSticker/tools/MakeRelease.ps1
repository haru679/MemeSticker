#============================================================
# MakeRelease — ビルドの出力から、配る zip を作る
#
#   3つの作り方がある（どれも x64\<構成>\ のビルドを使う）：
#     （何も付けない） 配る物の全部入り：release\MemeSticker_<版>.zip
#                      基盤と全プラグイン。友達に渡すパッチ・初めて入れる人向け。
#                      ランチャーの「更新…」で選ぶと、中身が違う物だけ入れ替わる。
#     -Plugin <名前>   プラグイン1つ：release\<名前>_<版>.zip（plugins\<名前>\ だけ）
#                      「更新…」で選ぶと、そのプラグインだけ入れ替わる（再起動しない）。
#     -Kit             プラグイン作者向けのキット：release\MemeSticker_SDK_<SDKの版>.zip
#                      runtime\（基盤だけ。プラグインは入れない）・sdk\・template\（F5 で基盤が起動する雛形）・
#                      samples\（見本のソース：シールド）・README.md・利用規約_プラグイン作者.txt。作り方の原本は tools\kit\。
#
#   ユーザーの物（user\）と開発の物（pdb・lib・テスト）は入れない。ユーザーの物は全部 user\ に
#   あるので、ここを除けば著作権のある画像や自分の設定は混ざらない。前の版の置き場所
#  （プラグインのフォルダの stickers\ や saves\ など）に残っている物も、念のため除く。
#
#   全部入りには release.json（基盤の版・入っているプラグインと版）を入れる。
#   ランチャーの「更新」は、これを見て「何が何に変わるか」を見せる。
#
#   -Config DevRelease で、開発版（基盤もプラグインも、開発用のキーが使える）を作る。zip の名前の末尾に _dev が付く。
#   開発版はプラグインごとに印が付く（Plugin.h の MEMESTICKER_DEV_MARK）ので、配った先でも
#   その DLL だけが開発版になる。お金を足すなどの壊れる操作も入るので、配る相手は作者が決める。
#
#   使い方：MakeRelease.bat（全部入り）・MakeDevRelease.bat（全部入りの開発版）・MakeKit.bat（キット）をダブルクリック
#           powershell -ExecutionPolicy Bypass -File tools\MakeRelease.ps1 -Plugin DataDiver -Config DevRelease
#           powershell -ExecutionPolicy Bypass -File tools\MakeRelease.ps1 -Plugin DataDiver
#           powershell -ExecutionPolicy Bypass -File tools\MakeRelease.ps1 -Config Debug
#============================================================
param(
	[string]$Config = "Release",
	[string]$Plugin = "",
	[switch]$Kit
)
$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $PSScriptRoot          # MemeSticker\（.slnx のある所）
$src = Join-Path $root "x64\$Config"
if (-not (Test-Path (Join-Path $src "MemeSticker.exe"))) {
	Write-Host "x64\$Config\MemeSticker.exe がありません。先に $Config でビルドしてください。" -ForegroundColor Red
	exit 1
}

# 版は1か所から読む（基盤＝AppVersion.h、SDK＝Plugin.h）
function ReadNumber([string]$file, [string]$name) {
	$text = Get-Content (Join-Path $root $file) -Raw -Encoding UTF8
	if ($text -match "$name\s*=?\s*(\d+)") { return $Matches[1] }
	throw "$file に $name が見つかりません"
}
$version = "{0}.{1}.{2}" -f (ReadNumber "host\Core\AppVersion.h" "kAppVersionMajor"),
	(ReadNumber "host\Core\AppVersion.h" "kAppVersionMinor"), (ReadNumber "host\Core\AppVersion.h" "kAppVersionPatch")
$sdk = "{0}.{1}" -f (ReadNumber "sdk\Plugin.h" "MEMESTICKER_SDK_MAJOR"), (ReadNumber "sdk\Plugin.h" "MEMESTICKER_SDK_MINOR")

$outRoot = Join-Path $root "release"
$suffix = if ($Config -eq "DevRelease") { "_dev" } else { "" }   # 開発版の zip の名前の末尾
New-Item -ItemType Directory -Path $outRoot -Force | Out-Null

# 入れない物
#   フォルダ：ユーザーの物（user・前の版の config・引き継ぎの backup）、更新の途中の物、
#             前の版でプラグインのフォルダに置いていた保存データ、作者キットの作業場所
#   ファイル：開発の物、前の版の保存データ
$excludeDirs = @(
	"user", "config", "backup", "_update_new", "_update_old",
	"stickers", "layouts", "exports", "imported", "saves", "obj"
)
$excludeFiles = @(
	"*.pdb", "*.lib", "*.exp", "*.ilk", "*.iobj", "*.ipdb",
	"MemeSticker_Tests.exe", "gtest*.*",
	"state.json", "presets.json", "settings.json", "save.json", "save.bin", "best.bin", "best.bin.*", "best.txt"
)

# from の中身を to へ写す（入れない物を除く）。/XD に名前だけを渡すと、どの深さのその名前のフォルダも除く
function CopyClean([string]$from, [string]$to, [string[]]$moreDirs = @()) {
	New-Item -ItemType Directory -Path $to -Force | Out-Null
	$dirs = $excludeDirs + $moreDirs
	robocopy $from $to /E /XD $dirs /XF $excludeFiles /NFL /NDL /NJH /NJS /NP | Out-Null
	if ($LASTEXITCODE -ge 8) { throw "写せませんでした（robocopy $LASTEXITCODE）：$from" }
}

# フォルダを zip に（中は withBase ならそのフォルダ1つ。名前は UTF-8、区切りは /）
function MakeZip([string]$dir, [string]$zip) {
	Add-Type -AssemblyName System.IO.Compression.FileSystem
	if (Test-Path $zip) { Remove-Item $zip -Force }
	[System.IO.Compression.ZipFile]::CreateFromDirectory($dir, $zip,
		[System.IO.Compression.CompressionLevel]::Optimal, $true, [System.Text.Encoding]::UTF8)
	$size = [math]::Round((Get-Item $zip).Length / 1MB, 1)
	Write-Host ""
	Write-Host "出来ました：release\$(Split-Path -Leaf $zip)（$size MB）" -ForegroundColor Green
}

function Fresh([string]$dir) {
	if (Test-Path $dir) { Remove-Item $dir -Recurse -Force }
	New-Item -ItemType Directory -Path $dir -Force | Out-Null
}

#--- プラグイン1つ ---------------------------------------------------------
if ($Plugin -ne "") {
	$pluginSrc = Join-Path $src "plugins\$Plugin"
	if (-not (Test-Path (Join-Path $pluginSrc "plugin.json"))) {
		Write-Host "x64\$Config\plugins\$Plugin\plugin.json がありません（フォルダの名前を確かめてください）" -ForegroundColor Red
		exit 1
	}
	$j = Get-Content (Join-Path $pluginSrc "plugin.json") -Raw -Encoding UTF8 | ConvertFrom-Json
	$stage = Join-Path $outRoot "_plugin\$Plugin"
	Fresh (Split-Path -Parent $stage)
	CopyClean $pluginSrc $stage
	MakeZip $stage (Join-Path $outRoot "$($Plugin)_$($j.version)$suffix.zip")
	Remove-Item (Split-Path -Parent $stage) -Recurse -Force
	Write-Host "  ランチャーの「更新…」で選ぶと、$Plugin だけ入れ替わります。"
	exit 0
}

#--- 作者キット ------------------------------------------------------------
if ($Kit) {
	$kitSrc = Join-Path $root "tools\kit"
	$kitRoot = Join-Path $outRoot "MemeSticker_SDK"
	Fresh $kitRoot
	# runtime：基盤だけ（自分のプラグインは入れない。作者の作る物だけが並ぶように）
	CopyClean $src (Join-Path $kitRoot "runtime") @("plugins")
	New-Item -ItemType Directory -Path (Join-Path $kitRoot "runtime\plugins") -Force | Out-Null
	# sdk：ヘッダ一式
	New-Item -ItemType Directory -Path (Join-Path $kitRoot "sdk") -Force | Out-Null
	Copy-Item (Join-Path $root "sdk\*.h") (Join-Path $kitRoot "sdk")
	# template：F5 で基盤が起動する雛形
	CopyClean (Join-Path $kitSrc "template") (Join-Path $kitRoot "template")
	# samples：見本のソース（読む用）
	foreach ($name in @("ShieldGuard")) {
		$to = Join-Path $kitRoot "samples\$name"
		New-Item -ItemType Directory -Path $to -Force | Out-Null
		Copy-Item (Join-Path $root "plugins\$name\*.cpp") $to
		CopyClean (Join-Path $root "plugins\$name\data") (Join-Path $to "data")
	}
	# 作者の利用規約（キットの一番上に置く。利用者の利用規約は runtime\ に入っている）
	Copy-Item (Join-Path $kitSrc "利用規約_プラグイン作者.txt") $kitRoot
	# README：版を入れて置く
	$readme = Get-Content (Join-Path $kitSrc "README.md") -Raw -Encoding UTF8
	$readme = $readme.Replace("{{SDK}}", $sdk).Replace("{{VERSION}}", $version)
	[System.IO.File]::WriteAllText((Join-Path $kitRoot "README.md"), $readme, (New-Object System.Text.UTF8Encoding $true))
	MakeZip $kitRoot (Join-Path $outRoot "MemeSticker_SDK_$sdk$suffix.zip")
	Write-Host "  基盤 $version・SDK $sdk。README.md の「1. 動かしてみる」から始められます。"
	exit 0
}

#--- 全部入り --------------------------------------------------------------
$stage = Join-Path $outRoot "MemeSticker$suffix"
Fresh $stage
CopyClean $src $stage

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
$json = "{`r`n  ""app"": ""MemeSticker"",`r`n  ""version"": ""$version"",`r`n  ""sdk"": ""$sdk"",`r`n  ""plugins"": [`r`n" + ($plugins -join ",`r`n") + "`r`n  ]`r`n}`r`n"
[System.IO.File]::WriteAllText((Join-Path $stage "release.json"), $json, (New-Object System.Text.UTF8Encoding $false))

MakeZip $stage (Join-Path $outRoot "MemeSticker_$version$suffix.zip")
Write-Host "  プラグイン $($plugins.Count) 個。user\ と開発の物は入っていません。"
