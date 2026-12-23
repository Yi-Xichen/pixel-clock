@echo off
chcp 65001 >nul
setlocal
cd /d "%~dp0"

if not exist ".venv\Scripts\pythonw.exe" (
  call "%~dp0setup_env.bat"
  if errorlevel 1 (
    echo.
    echo 环境准备失败，无法创建快捷方式。
    pause
    exit /b 1
  )
)

powershell -NoProfile -Command "$h='%~dp0'; $s=New-Object -ComObject WScript.Shell; $p=[IO.Path]::Combine([Environment]::GetFolderPath('Desktop'),[string]([char]0x50CF+[char]0x7D20+[char]0x65F6+[char]0x949F)+'.lnk'); $l=$s.CreateShortcut($p); $l.TargetPath=$h+'.venv\Scripts\pythonw.exe'; $l.Arguments=[char]34+$h+'run.py'+[char]34; $l.WorkingDirectory=$h; $i=$h+'pixelclock_desktop\assets\pixelclock.ico'; if(Test-Path $i){$l.IconLocation=$i+',0'}; $l.Description='Pixel Clock Desktop'; $l.Save(); Write-Host ('Shortcut created: '+$l.FullName)"
echo.
pause
