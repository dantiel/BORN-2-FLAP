# frozen_string_literal: true

module Born2Flap
  module UI
    module Views
      # In-game bird's-eye map overview. C++ has already switched the camera to
      # top-down; this panel adds the re-enter/resume action, the side POI list
      # (jump the view between them) and — once a spot is selected on the live
      # 3D terrain — "fly here" and "set as reset location" actions.
      class Map < ViewController
        view :panel, template: "map.umghaml"

        def panel_locals(locals = {})
          map_focus = (locals[:map_focus] || -1).to_i
          pois = (locals[:pois] || []).each_with_index.map do |p, i|
            { name: (p[:name] || "POI").to_s.gsub('"', "'"), focused: i == map_focus }
          end
          { pois: pois, has_selection: locals[:map_has_selection] ? true : false }
        end
      end
    end
  end
end
