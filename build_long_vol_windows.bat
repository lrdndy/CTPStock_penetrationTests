@echo off
rem ctp_long_vol.exe 与 ctp_stock_connect.exe 同源编译,统一入口已包含 long-vol 命令。
call "%~dp0build_windows.bat"
exit /b %errorlevel%
