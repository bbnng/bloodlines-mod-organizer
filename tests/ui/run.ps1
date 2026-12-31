# Runs the finished program with the test plugin against a made-up game, on a hidden desktop.
# Nothing of a real game is touched. Results: <Root>\test\results
# Build first (packaging\build.ps1, same Root), then tests\ui\game\build.bat.
# <Root>\test\zips needs these mods, all from the releases on github.com/bbnng (not for -Starts):
#   BLSE-0.8.4, EngineFixes-1.4.1, EngineFixes-1.5, MemoryLimitExpansion-1.3, GiltUI-1.1, GiltUI-1.2,
#   DeadWeight-0.8.7, AuspexAudio-1.0.1, Interactive_Lockpicking-1.1
# -Starts n: starts the game n times and nothing else (0: only opens and closes the program)
# -Saves: only the saves of a profile
# -Exe: only .exe installers, with a stand-in for one (tests\ui\game\installer.cpp)
# -T another folder: several runs side by side (make the downloads with one normal run first)
param([int]$Seconds=170,[string]$T='',[switch]$Saves,[switch]$Exe,[int]$Starts=-1,[string]$Stage='',[string]$Root=$(if($env:BMO_ROOT){$env:BMO_ROOT}else{'C:\bmo'}))
$Root=$Root.TrimEnd('\'); if(!$T){ $T="$Root\test" }; if(!$Stage){ $Stage="$Root\dist\Bloodlines Mod Organizer" }
$ErrorActionPreference='Stop'; $app="$T\app"; $g="$T\game"; $z="$Root\test\zips"; $r="$T\results"
if(Get-Process BloodlinesModOrganizer -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$app\*" }){ 'the program is running; nothing done'; exit 3 }
foreach($d in $g,$r,"$app\mods","$app\profiles","$app\overwrite","$app\downloads","$app\logs","$app\copy of the normal saves"){ if(Test-Path $d){ Remove-Item $d -Recurse -Force } }
New-Item -ItemType Directory -Force $g,$r,$z,$app | Out-Null
robocopy $Stage $app /E /NFL /NDL /NJH /NJS /NP /XO | Out-Null
Copy-Item $Root\build\uitest\bmo_uitest.dll "$app\plugins\" -Force
# the game
function W($f,$t){ New-Item -ItemType Directory -Force (Split-Path $f) | Out-Null; [IO.File]::WriteAllText($f,$t) }
New-Item -ItemType Directory -Force $g | Out-Null; Copy-Item $Root\build\fakegame\Vampire.exe $g; W "$g\Vampire\cfg\config.cfg" ''; W "$g\Vampire\materials\test\skin.vmt" 'game'
W "$g\Unofficial_Patch\gameinfo.txt" 'Hint "Unofficial Patch 12.0: Bug Fixes and Restored Content."'; W "$g\Unofficial_Patch\cfg\config.cfg" "volume `"1`"`r`n"
W "$g\Unofficial_Patch\save\quick.sav" 'x'; W "$g\Unofficial_Patch\materials\test\skin.vmt" 'patch'
foreach($f in 'Steam.dll','dbghelp.dll','vampire.dat','a_basetexture.tth','noseqence.txt','Bin\dbghelp.dll'){ W "$g\$f" "original $f" }  # the patch's Vampire.exe deletes these
foreach($v in 'ant2684-fixes-adjustments','wesp-fixes','vtmb-tweaks'){ W "$g\Bin\loader\$v.vtm" 'x' }
$m="$g\Bin\loader\blse\mods"
W "$m\old_friend\mod.ini" "[mod]`r`nname = Old Friend`r`nversion = 2.1`r`nauthor = Somebody`r`n"; W "$m\old_friend\old_friend.ini" "[x]`r`nvolume = 7`r`n"; W "$m\old_friend\blse\scripts\old.py" ''
W "$m\sleeper\blse\scripts\s.py" ''
$lo="# my own notes`r`n`r`nold_friend # the first one`r`n-sleeper`r`n# below: later`r`n-gone_mod`r`n"; W "$m\loadorder.txt" $lo; if(!(Test-Path "$z\loadorder_start.txt")){ W "$z\loadorder_start.txt" $lo }
if($Saves){ foreach($f in 'gone.sav','hidden.sav','quick.tga'){ W "$g\Unofficial_Patch\save\$f" "normal $f" }; $env:BMO_TEST_SAVES='1' } else { Remove-Item Env:BMO_TEST_SAVES -ErrorAction SilentlyContinue }
# an installer like the patch's: a folder with its files beside it, some of them are in the game already
Remove-Item Env:BMO_TEST_EXE -ErrorAction SilentlyContinue
if($Exe){
 $env:BMO_TEST_EXE="$T/installers" -replace '\\','/'; if(Test-Path "$T\installers"){ Remove-Item "$T\installers" -Recurse -Force }; $i="$T\installers\VTMBup121.rc1 80 2 2026-01-02T03-04Z AbCd1234"
 foreach($f in 'Vampire\pack000.vpk','Vampire\pack102.vpk','Vampire\maps\graphs\a.ain','Vampire\sound\a.wav','Vampire\dlls\vampire.dll','Unofficial_Patch\python\fileutil.py','Unofficial_Patch\python\vamputil.py','Unofficial_Patch\python\left_over.py','Bin\engine.dll'){ W "$g\$f" "old $f" }
 foreach($f in 'Vampire\pack102.vpk','Vampire\maps\graphs\a.ain','Unofficial_Patch\python\fileutil.py','Unofficial_Patch\materials\test\skin.vmt'){ New-Item -ItemType Directory -Force (Split-Path "$i files\$f") | Out-Null; Copy-Item "$g\$f" "$i files\$f" }
 foreach($f in 'Vampire.exe','Vampire\dlls\vampire.dll','Unofficial_Patch\python\vamputil.py','Unofficial_Patch\cfg\default.cfg','Bin\loader\loader.ini','unins000.exe'){ W "$i files\$f" "new $f" }
 W "$i files\Unofficial_Patch\gameinfo.txt" 'Hint "Unofficial Patch 12.1: Bug Fixes and Restored Content."'; Copy-Item "$Root\build\fakegame\installer.exe" "$i.exe"
 W "$app\profiles\Default\settings.ini" "[General]`r`nselected_executable=Bloodlines without the patch`r`n"
 New-Item -ItemType Directory -Force "$app\downloads" | Out-Null; Copy-Item "$i.exe" "$app\downloads\"; Copy-Item "$i files" "$app\downloads\" -Recurse
}
# downloads
if($Starts -lt 0 -and !$Exe){ foreach($f in 'BLSE-0.8.4','EngineFixes-1.4.1','EngineFixes-1.5','MemoryLimitExpansion-1.3','GiltUI-1.1','GiltUI-1.2','DeadWeight-0.8.7','AuspexAudio-1.0.1','Interactive_Lockpicking-1.1'){ if(!(Test-Path "$z\$f.zip")){ "missing: $z\$f.zip"; exit 2 } } }
function Zip($name,$files){ $s="$T\pack"; if(Test-Path $s){ Remove-Item $s -Recurse -Force }; foreach($k in $files.Keys){ W "$s\$k" $files[$k] }; if(Test-Path "$z\$name"){ Remove-Item "$z\$name" }; Compress-Archive "$s\*" "$z\$name"; Remove-Item $s -Recurse -Force }
if(!(Test-Path "$z\needy.zip")){
 Zip 'skin_a.zip' @{'skin_a\mod.ini'="[mod]`r`nname = Skin A`r`n";'skin_a\materials\test\skin.vmt'='a';'readme.txt'='a'}
 Zip 'skin_b.zip' @{'skin_b\mod.ini'="[mod]`r`nname = Skin B`r`n";'skin_b\materials\test\skin.vmt'='b';'readme.txt'='b'}
 Zip 'loose.zip' @{'materials\test\skin.vmt'='loose';'readme.txt'='l'}
 Zip 'two_mods.zip' @{'pack_one\mod.ini'="[mod]`r`nname = Pack One`r`nversion = 1.0`r`n";'pack_one\blse\items.txt'='x';'pack_two\mod.ini'="[mod]`r`nname = Pack Two`r`n";'pack_two\blse\scripts\t.py'=''}
 Zip 'needy.zip' @{'needy\mod.ini'="[mod]`r`nname = Needy`r`nversion = 0.1`r`nrequires = not_there >= 2.0, engine_fixes`r`n";'needy\blse\scripts\n.py'=''}
}
# a total conversion like Clan Quest UPgraded, an addition for it
if(!(Test-Path "$z\conversion_add.zip")){
 Zip 'conversion.zip' @{'TQM\gameinfo.txt'="`"GameInfo`"`r`n{`r`n    Game    `"Test Quest: Mod`"`r`n}`r`n";'TQM\cfg\user.cfg'='u';'TQM\materials\test\skin.vmt'='conversion'}
 Zip 'conversion_add.zip' @{'TQM\materials\test\skin.vmt'='addition'}
}
if(!(Test-Path "$z\patch.zip")){ Zip 'patch.zip' @{'Unofficial_Patch\gameinfo.txt'='Hint "Unofficial Patch 12.5: Test."';'Unofficial_Patch\cfg\default.cfg'='d';'Unofficial_Patch\materials\test\patch.vmt'='p';'Bin\loader\wesp-fixes.vtm'='x'} }
W "$app\portable.txt" ''
# as Windows' own unpacker leaves them; the second one is not a part of the program
if($Starts -lt 0 -and !$Saves -and !$Exe){ W "$app\plugins\stranger.dll" 'x'; foreach($f in 'helper.exe','plugins\stranger.dll'){ Set-Content "$app\$f" -Stream Zone.Identifier "[ZoneTransfer]`r`nZoneId=3" } }
W "$app\ModOrganizer.ini" "[General]`r`ngameName=Vampire: The Masquerade - Bloodlines`r`ngamePath=@ByteArray($($g -replace '\\','\\'))`r`nselected_profile=@ByteArray(Default)`r`nfirst_start=true`r`n`r`n[Settings]`r`noffline_mode=true`r`n$(if($Saves){"profile_local_saves=true`r`nprofile_local_inis=true`r`n"})"
Add-Type @"
using System;using System.Runtime.InteropServices;
public static class HD {
 [StructLayout(LayoutKind.Sequential,CharSet=CharSet.Unicode)] public struct SI{public int cb;public string r1;public string desk;public string title;public int x,y,xs,ys,xc,yc,fill,flags;public short show,r2;public IntPtr r3,i,o,e;}
 [StructLayout(LayoutKind.Sequential)] public struct PI{public IntPtr p,t;public int pid,tid;}
 [DllImport("user32.dll",CharSet=CharSet.Unicode,SetLastError=true)] static extern IntPtr CreateDesktopW(string n,IntPtr a,IntPtr b,int f,uint acc,IntPtr sa);
 [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)] static extern bool CreateProcessW(string a,string c,IntPtr pa,IntPtr ta,bool inh,uint f,IntPtr env,string dir,ref SI si,out PI pi);
 static IntPtr desk;
 public static int Start(string cmd,string dir){ if(desk==IntPtr.Zero) desk=CreateDesktopW("bmouitest"+System.Diagnostics.Process.GetCurrentProcess().Id,IntPtr.Zero,IntPtr.Zero,0,0x10000000,IntPtr.Zero); SI s=new SI(); s.cb=Marshal.SizeOf(typeof(SI)); s.desk="bmouitest"+System.Diagnostics.Process.GetCurrentProcess().Id; PI p; if(!CreateProcessW(null,cmd,IntPtr.Zero,IntPtr.Zero,false,0,IntPtr.Zero,dir,ref s,out p)) throw new Exception("start "+Marshal.GetLastWin32Error()); return p.pid; }
}
"@
if($Starts -ge 0){ $env:BMO_TEST_STARTS="$Starts" } else { Remove-Item Env:BMO_TEST_STARTS -ErrorAction SilentlyContinue }
$env:BMO_TEST_SYMBOLS="$Root\build\modorganizer\src;$Root\build\install\pdb;$Root\build\uitest;$Root\build\bmo_uitest"
$env:BMO_TEST_ZIPS=($z -replace '\\','/'); $env:BMO_TEST_RESULTS=($r -replace '\\','/')
$t0=Get-Date; $p=Get-Process -Id ([HD]::Start("`"$app\BloodlinesModOrganizer.exe`" --multiple",$app)); $null=$p.Handle
while(!$p.HasExited -and ((Get-Date)-$t0).TotalSeconds -lt $Seconds){ Start-Sleep -Milliseconds 300 }
"ended: $($p.HasExited), code $(if($p.HasExited){$p.ExitCode}), after $([int]((Get-Date)-$t0).TotalSeconds) s"
if(!$p.HasExited){ $p.Kill() }
if(Test-Path "$r\crash.txt"){ 'CRASHED:'; Get-Content "$r\crash.txt" }
if(Test-Path "$r\result.txt"){ Get-Content "$r\result.txt" -Encoding utf8 }
