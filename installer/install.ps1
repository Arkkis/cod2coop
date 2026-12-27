# install.ps1 [-Uninstall] [-Game folder] -- puts the co-op mod (d3d9.dll) beside CoD2SP_s.exe, or takes it away. Without a folder it asks Steam's library list.
param([switch]$Uninstall, [string]$Game)
$ErrorActionPreference = 'Stop'
function Ours($f) { [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($f)).Contains('coop_popmenu') }
function In-Folder($name) { [IO.Path]::Combine($Game, $name) }
try {
	if (-not $Game) {
		$steam = @(foreach ($k in 'HKCU:\Software\Valve\Steam', 'HKLM:\SOFTWARE\WOW6432Node\Valve\Steam') { $v = Get-ItemProperty $k -ErrorAction SilentlyContinue; if ($v) { $v.SteamPath; $v.InstallPath } }) | Where-Object { $_ }
		foreach ($s in $steam) {
			$list = [IO.Path]::Combine($s, 'steamapps', 'libraryfolders.vdf'); if (-not [IO.File]::Exists($list)) { continue }
			foreach ($m in [regex]::Matches([IO.File]::ReadAllText($list), '"path"\s+"([^"]+)"')) {
				$g = [IO.Path]::Combine($m.Groups[1].Value.Replace('\\', '\'), 'steamapps', 'common', 'Call of Duty 2')
				if (-not $Game -and [IO.File]::Exists([IO.Path]::Combine($g, 'CoD2SP_s.exe'))) { $Game = $g } } }
	}
	if (-not $Game -or -not [IO.File]::Exists((In-Folder 'CoD2SP_s.exe'))) { Write-Host 'Call of Duty 2 was not found. Give its folder: install.bat -Game "C:\path\to\Call of Duty 2"'; exit 1 }
	$dll = In-Folder 'd3d9.dll'; $old = In-Folder 'd3d9.dll.before-coop'; $new = [IO.Path]::Combine($PSScriptRoot, 'd3d9.dll')
	if ($Uninstall) {
		if (-not [IO.File]::Exists($dll) -or -not (Ours $dll)) { Write-Host "The co-op mod is not installed in $Game"; exit 0 }
		[IO.File]::Delete($dll); if ([IO.File]::Exists($old)) { [IO.File]::Move($old, $dll) }
		Write-Host "Co-op mod removed from $Game"
		Write-Host 'Left there, if you used it, to delete by hand: d3d9.ini, coop-host.key, the texts and logs coop*.txt and coop*.log, main\coop-saves.dat, main\demos\coop.spd, and the co-op saves in main\players\<profile>\coop'; exit 0
	}
	# the mod works with one build of the game only: the one with this time in its header (Steam), or with the same code under another header (disc)
	$exe = [IO.File]::ReadAllBytes((In-Folder 'CoD2SP_s.exe')); $pe = [BitConverter]::ToInt32($exe, 60)
	$code = if ($exe.Length -gt 0x169000) { [BitConverter]::ToString([Security.Cryptography.SHA256]::Create().ComputeHash($exe, 0x2000, 0x167000)).Replace('-', '') }
	if ([BitConverter]::ToUInt32($exe, $pe + 8) -ne 0x442ca3f7 -and $code -ne '3fae47e46dac9aaa515d68d58489338ebe43b65d2bff4ac047307e66c23fa680') { Write-Host 'This is another version of Call of Duty 2 (CoD2SP_s.exe) than the one the co-op mod is made for: version 1.3. Nothing was changed.'; exit 1 }
	if (-not [IO.File]::Exists($new)) { Write-Host 'd3d9.dll is missing beside this script. Unpack the whole zip first.'; exit 1 }
	if ([IO.File]::Exists($dll) -and -not (Ours $dll)) { # another mod's file: kept, and put back by -Uninstall
		if ([IO.File]::Exists($old)) { Write-Host "$dll belongs to another mod and $old exists already. Nothing was changed."; exit 1 }
		[IO.File]::Move($dll, $old); Write-Host "Another mod's d3d9.dll was kept as d3d9.dll.before-coop" }
	[IO.File]::Copy($new, $dll, $true)
	Write-Host "Co-op mod installed in $Game"; Write-Host 'Start the game and choose Co-op in the main menu.'
} catch { Write-Host "Failed: $($_.Exception.Message)"; Write-Host 'Close the game first. If the folder is protected, run this as administrator.'; exit 1 }
