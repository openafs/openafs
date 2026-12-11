@echo off
rem Create a directory and any missing parents, like mkdir -p.
rem Unlike md, do not fail when the directory already exists.

setlocal EnableExtensions
set "target=%~1"

if exist "%target%\" exit /b 0
md "%target%" || exit /b 1
