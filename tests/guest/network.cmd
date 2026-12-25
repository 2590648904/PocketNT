@echo off
rem Needs the internet: names, ICMP, TCP and TLS through Windows' own services.
nslookup example.com >nul 2>nul
echo nslookup %errorlevel%
ping.exe -n 1 example.com >nul
echo ping %errorlevel%
ping.exe -4 -n 1 -w 1000 192.0.2.77 >nul
echo ping nobody %errorlevel%
curl.exe -s -o nul -w "http %%{http_code}" http://example.com/
echo.
curl.exe -s -o nul -w "https %%{http_code}" https://example.com/
echo.
curl.exe -s -o nul https://expired.badssl.com/
echo expired certificate %errorlevel%
netstat.exe -an | find /c "LISTENING" >nul
echo netstat %errorlevel%
