@echo off
chcp 65001 >nul
setlocal
cd /d "%~dp0"

if exist ".venv\Scripts\python.exe" (
  ".venv\Scripts\python.exe" -c "import webview, numpy, soundcard, pypinyin, winrt.windows.media.control" >nul 2>&1
  if not errorlevel 1 exit /b 0
)

echo 首次启动：正在准备 Python 运行环境，请稍候...
set "PY="
py -3 -c "import sys" >nul 2>&1
if not errorlevel 1 set "PY=py -3"
if not defined PY (
  python -c "import sys" >nul 2>&1
  if not errorlevel 1 set "PY=python"
)
if not defined PY (
  echo.
  echo 未找到 Python，请先安装 Python 3.10 或更高版本，安装时勾选 "Add python.exe to PATH"。
  exit /b 1
)

if not exist ".venv\Scripts\python.exe" (
  %PY% -m venv .venv
  if errorlevel 1 (
    echo 创建虚拟环境失败。
    exit /b 1
  )
)

".venv\Scripts\python.exe" -m pip install -r requirements.txt
if errorlevel 1 (
  echo 安装依赖失败，请检查网络后重试。
  exit /b 1
)
exit /b 0
