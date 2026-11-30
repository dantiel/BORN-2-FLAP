"""Restore the shared wind parameter lost by the older weather migration."""
def repair():
    import unreal as u
    e,m=u.EditorAssetLibrary,u.MaterialEditingLibrary
    mpc=u.load_asset('/Game/Weather/MPC_Weather')
    assert mpc
    vectors=list(mpc.get_editor_property('vector_parameters'))
    restored=False
    if 'Wind' not in [str(p.get_editor_property('parameter_name')) for p in vectors]:
        p=u.CollectionVectorParameter()
        p.set_editor_property('parameter_name','Wind')
        p.set_editor_property('default_value',u.LinearColor(1.,0.,0.,0.))
        vectors.append(p)
        mpc.set_editor_property('vector_parameters',vectors)
        assert e.save_loaded_asset(mpc)
        restored=True
    paths=['/Game/Yunsha/Materials/M_JadeSpring','/Game/Shiomori/Materials/M_CoastalBark']
    paths+=['/Game/Nature/M_'+name+'_Foliage' for name in
            ['fern_02','fir_sapling_medium','grass_medium_01','jacaranda_tree','island_tree_01']]
    paths+=['/Game/WorldAssets/Yunsha/OasisPalm/Materials/M_PalmFrond%d'%i for i in range(4)]
    count=0
    for path in paths:
        mat=u.load_asset(path)
        if not mat: continue
        changed=False
        for node in m.get_material_expressions(mat):
            if isinstance(node,u.MaterialExpressionCollectionParameter) and node.get_editor_property('collection')==mpc:
                name=str(node.get_editor_property('parameter_name'))
                if name=='None' or (name=='Wind' and restored):
                    node.set_editor_property('parameter_name','Wind')
                    changed=True
        if changed:
            m.recompile_material(mat)
            assert e.save_loaded_asset(mat)
            count+=1
    u.log('YUNSHA_WIND_BINDINGS_REPAIRED '+str(count))
