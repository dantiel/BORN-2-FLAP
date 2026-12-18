"""Import the two generated Murex-Spire Airport radio songs into
/Game/Murex/Audio as SoundWave assets, so the data-driven radio playlist
(Config/DefaultGame.ini) can reference them by name.
"""
import sys
from pathlib import Path
import unreal as u

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from project_guard import require_project
require_project()

A = u.AssetToolsHelpers.get_asset_tools()
E = u.EditorAssetLibrary

ROOT = '/Game/Murex'
SRC = Path(r'G:/Downloads')
E.make_directory(ROOT + '/Audio')

TRACKS = [
    ('Murex-Spire Airport I.mp3', 'MUREX_SPIRE_AIRPORT_I'),
    ('Murex-Spire Airport II.mp3', 'MUREX_SPIRE_AIRPORT_II'),
]

for filename, name in TRACKS:
    src = SRC / filename
    assert src.exists(), 'Missing source MP3: ' + str(src)
    task = u.AssetImportTask()
    task.filename = str(src)
    task.destination_path = ROOT + '/Audio'
    task.destination_name = name
    task.automated = True
    task.replace_existing = True
    task.save = True
    A.import_asset_tasks([task])

    sound = u.load_asset(ROOT + '/Audio/' + name)
    assert sound, 'Import produced no asset: ' + name
    # Full compositions, not loops: the radio station crossfades between tracks.
    sound.set_editor_property('looping', False)
    E.save_loaded_asset(sound)
    print('MUREX_RADIO_IMPORTED', name)
