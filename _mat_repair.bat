@echo off
"V:\UE_5.8\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "V:/BORN 2 FLAP/Unreal/Born2Flap/Born2Flap.uproject" -ExecutePythonScript="V:/BORN 2 FLAP/Unreal/Born2Flap/Tools/repair_john_isis_material_usage.py" -unattended -nop4 -nosplash -stdout -log="V:/BORN 2 FLAP/_mat_repair.log" > "V:/BORN 2 FLAP/_mat_repair_stdout.log" 2>&1
echo EXIT=%ERRORLEVEL% > "V:/BORN 2 FLAP/_mat_repair_exit.log"
