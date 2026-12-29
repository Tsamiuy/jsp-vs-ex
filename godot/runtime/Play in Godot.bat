@echo off
rem Starts the port inside Godot with the folders and the way written in play_in_godot.ini (copy it from play_in_godot.ini.example first).
title J-Stars in Godot
python "%~dp0play_in_godot.py" --settings "%~dp0play_in_godot.ini" %*
if errorlevel 1 pause
