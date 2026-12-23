@echo off
chcp 65001 >nul
setlocal
cd /d "%~dp0"

call "%~dp0setup_env.bat"
if errorlevel 1 (
  echo.
  echo 启动失败：运行环境未准备好。
  pause
  exit /b 1
)

start "" ".venv\Scripts\pythonw.exe" "%~dp0run.py" %*
exit /b 0
