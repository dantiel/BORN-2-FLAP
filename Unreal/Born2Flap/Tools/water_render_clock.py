"""Use the renderer's unquantized game clock for water material animation."""
def use_render_clock(m):
    import unreal as u
    L=u.MaterialEditingLibrary
    expressions=list(L.get_material_expressions(m))
    clocks=[e for e in expressions if isinstance(e,u.MaterialExpressionCollectionParameter)
            and str(e.get_editor_property('parameter_name'))=='WaveTime']
    if not clocks:return
    clock=next((e for e in expressions if str(e.get_editor_property('desc'))=='B2F_WATER_RENDER_CLOCK'),None)
    if not clock:
        clock=L.create_material_expression(m,u.MaterialExpressionTime)
        clock.set_editor_property('desc','B2F_WATER_RENDER_CLOCK')
        clock.set_editor_property('ignore_pause',False)
        clock.set_editor_property('override_period',False)
    for parent in expressions:
        names=L.get_material_expression_input_names(parent)
        sources=L.get_inputs_for_material_expression(m,parent)
        for name,source in zip(names,sources):
            if source in clocks:
                assert L.connect_material_expressions(clock,'',parent,name)
