@echo off
chcp 65001 >nul
title Arduino Mega PC Control Panel - Windows Agent
cd /d "%~dp0.."
python -u pc-agent/pc_agent.py
pause
