@echo off
chcp 65001 >nul
title 实验四 上位机 - ENV / STATION
cd /d "%~dp0"

set "PY="
where python >nul 2>nul && set "PY=python"
if not defined PY if exist "C:\Users\axel\AppData\Local\Python\pythoncore-3.15-64\python.exe" set "PY=C:\Users\axel\AppData\Local\Python\pythoncore-3.15-64\python.exe"
if not defined PY (
  echo 没有找到 python，请先安装 Python 3。
  pause
  exit /b 1
)

start "" http://127.0.0.1:8765
"%PY%" app.py --port COM7 --http 8765
pause
