"""Rebuild only the Lunya jade-spring water material (M_JadeSpring).

Pulls the exact lake_water_material() + its helpers out of create_yunsha_map.py
via AST (never executes the full map generator), then regenerates and saves the
single translucent water material asset. The level keeps its existing reference
to the same asset path, so no map reload is required.
"""
import ast
import sys
from pathlib import Path
import unreal as u

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from project_guard import require_project
require_project()

A = u.AssetToolsHelpers.get_asset_tools()
E = u.EditorAssetLibrary
M = u.MaterialEditingLibrary
ROOT = '/Game/Yunsha'

source = ast.parse((HERE / 'create_yunsha_map.py').read_text(encoding='utf-8'))
helpers = {'expr', 'link', 'out', 'scalar', 'color', 'custom', 'custom1', 'lake_water_material'}
body = [n for n in source.body
        if (isinstance(n, ast.FunctionDef) and n.name in helpers)
        or (isinstance(n, ast.Assign)
            and any(isinstance(t, ast.Name) and t.id == '_RIPPLE_DECL' for t in n.targets))]
exec(compile(ast.Module(body=body, type_ignores=[]), str(HERE / 'create_yunsha_map.py'), 'exec'))

mat = lake_water_material()
assert mat is not None, 'M_JadeSpring regeneration failed'
u.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
u.log('YUNSHA_WATER_REFRESHED ' + str(mat.get_path_name()))
