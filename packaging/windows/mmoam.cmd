@echo off
rem Portable launcher for the MMO Addon Manager.
rem
rem It keeps every piece of app state next to the executable, so the whole
rem folder can be moved or handed to someone else as one unit:
rem
rem   <app>\mmoam.exe        the app
rem   <app>\portable         the marker file logging::stateDir() looks for
rem   <app>\data\config      settings.json and the key bindings
rem   <app>\data\state       mmoam.log, ttc.log, installer.log, ttc-heartbeat
rem   <app>\data\cache       the catalog index, categories and details
rem
rem The env vars below are read by the app itself:
rem   MMOAM_CONFIG_DIR  src/backend.cpp, src/keybindings.cpp, src/ttcmanager.cpp
rem   MMOAM_STATE_DIR   src/logging.cpp (the log and TTC state directory)
rem   MMOAM_CACHE_DIR   src/logging.cpp (the catalog cache directory)
rem
rem The marker file <app>\portable is what puts the state directory next to
rem the executable even without MMOAM_STATE_DIR: logging::stateDir() looks
rem for a file with that name next to the exe. The packaging script writes
rem it into the zip, and this script recreates it if it went missing.

setlocal

rem %~dp0 ends with a backslash, so the paths below are already absolute.
set "MMOAM_CONFIG_DIR=%~dp0data\config"
set "MMOAM_STATE_DIR=%~dp0data\state"
set "MMOAM_CACHE_DIR=%~dp0data\cache"
set "XDG_CACHE_HOME=%~dp0data\cache"

if not exist "%~dp0portable" (
    rem The portable marker; the app also writes it when it starts.
    > "%~dp0portable" echo portable
)

if not exist "%MMOAM_CONFIG_DIR%" mkdir "%MMOAM_CONFIG_DIR%"
if not exist "%MMOAM_STATE_DIR%" mkdir "%MMOAM_STATE_DIR%"
if not exist "%MMOAM_CACHE_DIR%" mkdir "%MMOAM_CACHE_DIR%"

rem Run the app from its own directory, so its relative paths (and the
rem portable marker) resolve against the folder that holds this script.
cd /d "%~dp0"
"%~dp0mmoam.exe" %*

endlocal
