@echo off
rem The phone's time zone is Windows' too. The script gives _helper.cmd a time of 0:00 UTC.
for %%f in (C:\t\_helper.cmd) do echo %%~tf
for /f "tokens=3" %%b in ('reg query HKLM\SYSTEM\CurrentControlSet\Control\TimeZoneInformation /v ActiveTimeBias') do set /a bias=%%b
for /f "tokens=2,*" %%a in ('reg query HKLM\SYSTEM\CurrentControlSet\Control\TimeZoneInformation /v TimeZoneKeyName') do echo zone %%b
echo bias %bias%
