"""Shared run-up history for porous beach materials; preserves authored sand."""
from pathlib import Path


def with_swash_history(code):
    marker='// B2F_SWASH_WETNESS'
    if marker in code:
        code=code.split('// B2F_ORIGINAL_WETNESS\n',1)[1].rsplit('\n*/',1)[0]
    if 'depth+warp' not in code or ', depth);' not in code:
        return code
    start=code.rindex('return float2(')
    end=code.index(', depth);',start)
    instantaneous=code[start+len('return float2('):end]
    original=code
    tail='''float reached=Surf.WetHistory(P.x,P.y-edge,WT);
    // Only the actual beach surface absorbs the wash; raised rock faces do not.
    reached*=1-smoothstep(12,65,P.z-Surf.Ground(P.x,P.y-edge));
    return float2(max(INSTANT,reached),depth);'''.replace('INSTANT',instantaneous)
    profile=(Path(__file__).with_name('surf_profile.hlsl')).read_text()
    return marker+'\n'+profile+code[:start]+tail+code[end+len(', depth);'):]+'\n/*\n// B2F_ORIGINAL_WETNESS\n'+original+'\n*/'


def with_wet_response(code):
    import re
    if '// B2F_SOAKED_RESPONSE' in code:return code
    original=code
    if 'col = lerp(col, col *' in code and 'W.x' in code:
        code=re.sub(r'col = lerp\(col, col \* (float3\([^)]*\)), W.x\);',
                    r'col = lerp(col, col * \1 * .84, W.x);',code)
    if 'float2 slope = base + fp + undu + rgrad;' in code:
        code=code.replace('float2 slope = base + fp + undu + rgrad;',
                          'float2 slope = (base + fp + undu + rgrad)*lerp(1,.32,W.x);')
    if 'return lerp(r, r *' in code:
        code=re.sub(r'return lerp\(r, r \* [^,]+, W.x\);',
                    'return lerp(r, .18+.08*r, W.x);',code)
    return code+'\n// B2F_SOAKED_RESPONSE' if code!=original else code


def repair_saved_sand():
    import unreal as u
    L=u.MaterialEditingLibrary
    count=0
    for path in u.EditorAssetLibrary.list_assets('/Game/Shiomori/Materials',recursive=True,include_folder=False):
        if '/M_' not in path:continue
        m=u.load_asset(path)
        if not isinstance(m,u.Material):continue
        changed=False
        for e in L.get_material_expressions(m):
            if not isinstance(e,u.MaterialExpressionCustom):continue
            code=e.get_editor_property('code')
            if 'depth+warp' in code and 'float waveZ=H*shore' in code:
                # Strip the embedded original without retaining its comment terminator.
                if '// B2F_ORIGINAL_WETNESS\n' in code:
                    code=code.split('// B2F_ORIGINAL_WETNESS\n',1)[1].rsplit('\n*/',1)[0]
                e.set_editor_property('code',with_swash_history(code));changed=True
            else:
                response=with_wet_response(code)
                if response!=code:e.set_editor_property('code',response);changed=True
        if changed:
            from water_render_clock import use_render_clock
            use_render_clock(m)
            errors=L.recompile_material(m);assert not errors,errors
            assert u.EditorAssetLibrary.save_loaded_asset(m,only_if_is_dirty=False)
            count+=1;u.log('SWASH_SAND_SAVED '+path)
    assert count>0,'No shared sand wetness expressions found'
    u.log('SWASH_SAND_READY '+str(count))

if __name__=='__main__':repair_saved_sand()
