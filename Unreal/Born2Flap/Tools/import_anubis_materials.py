"""Wire Anubis_Body PBR material onto the already-imported SK_Anubis mesh.

Reuses import_avatar_anubis._build_materials() WITHOUT the delete/re-import
of mesh + clips. Run headless (editor closed):

  UnrealEditor-Cmd.exe Born2Flap.uproject -run=pythonscript ^
    -script="Tools/import_anubis_materials.py" -unattended -nop4 -nosplash ^
    -nullrhi -nosound -stdout -abslog=Saved/Logs/anubis_materials.log
"""
from pathlib import Path
import sys

_HERE = Path(__file__).resolve()
sys.path.insert(0, str(_HERE.parent))

import import_avatar_anubis as ia

print('ANUBIS_MATERIALS_BEGIN')
ia._build_materials()
print('ANUBIS_MATERIALS_DONE')
