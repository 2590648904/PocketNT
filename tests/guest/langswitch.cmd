@echo off
rem Keyboard languages: Alt+Shift changes the language and Ctrl+Shift the layout of the same language (src\langswitch.cpp).
if exist C:\t\input.txt del C:\t\input.txt
C:\t\langswitch.exe
if exist C:\t\input.txt del C:\t\input.txt
