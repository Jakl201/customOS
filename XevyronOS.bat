@echo off
rem Double-click to build and start Xevyron OS.
python "%~dp0run.py" %*
if errorlevel 1 pause
