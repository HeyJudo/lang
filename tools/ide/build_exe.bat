@echo off
rem Builds "Epsilon IDE.exe" in the repository root. Needs: python -m pip install pyinstaller
setlocal
cd /d "%~dp0..\.."
python -m PyInstaller --noconfirm --onefile --windowed --name "Epsilon IDE" ^
  --icon "%~dp0epsilon.ico" --add-data "%~dp0epsilon.ico;." ^
  --distpath . --workpath "%TEMP%\epsilon-ide-build" --specpath "%TEMP%\epsilon-ide-build" ^
  "%~dp0epsilon_ide.py"
if errorlevel 1 (
  echo.
  echo BUILD FAILED. If it says "Access is denied", close Epsilon IDE first, then run this again.
  exit /b 1
)
echo.
echo Done: "%cd%\Epsilon IDE.exe"  (run cmake --build build first so build\epsilon-lexer.exe and build\epsilon-parser.exe exist)
