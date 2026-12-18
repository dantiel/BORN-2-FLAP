# frozen_string_literal: true
module Born2Flap
  module UI
    module Views
      class Preferences < ViewController
        view :panel, template: 'preferences.umghaml', theme: 'preferences.umgss'
        def panel_locals(locals = {})
          base = { page: 0, graphics_quality: 0, ui_scale: 1.0, view_distance: 1.0, lang: 'en', camera_fpv: false, fpv_angle: 0,
            wetness_intensity: 0.75, wind_intensity: 1.0, surf_detail: 2, surf_spray: 1.0,
            cloud_quality: 2,
            freelook_invert: false, wingbeat_volume: 1, radio_volume: 0.5, keybindings: [],
            display_mode: 1, display_follow_system: true, display_resolution: 0,
            avatar_enabled: true, avatar_person: 0, trick_toasts: true,
            # CONTROL tab (input shaping + flight helpers, moved from the desk).
            mouse_gains: [1, -1, 1], control_expo: 65, speed_modifier: 0.5,
            flight_safety: 1, replay_spirits: true, frontend: false, is_mobile: false,
            # SIMULATION (solver accuracy vs. cost) — persisted in C++ [Simulation].
            solver_tolerance: 50, solver_iterations: 15, solver_rate: 120, wake_hz: 60,
            aero_detail: 2, wake_model: 2, aero_strips: 16,
            # AUDIO tab: on-foot pilot footsteps (0..1).
            footstep_volume: 1,
            # MOBILE twin-stick layout + VISUAL extras (ported from native menu).
            mobile_throttle_stick: 0, mobile_roll_stick: 1,
            motion_blur: 0.0, show_fps: false,
            # INPUT VISUALIZER (F9 overlay) — VISUAL tab behaviour toggles.
            mouse_indicator_auto: true, rc_sticks_always: true
          }.merge(locals).merge(page: locals.fetch(:preferences_page,0))
          # Telemetry publishes expo as 0..1; the slider speaks 0..100 %.
          base[:control_expo] = base[:control_expo].to_f * 100
          # Group the flat binding list by its C++ category so the KEY BINDINGS
          # tab can fold each group independently (Section widgets).
          base[:keybind_groups] = keybind_groups(base[:keybindings])
          base
        end

        private

        # Collapse the flat binding list into ordered groups keyed by C++ category
        # (FLIGHT / CAMERA / UI / DEBUG / AUDIO), preserving catalogue display order.
        def keybind_groups(bindings)
          groups = {}
          Array(bindings).each do |binding|
            category = binding[:category].to_s
            category = 'BINDINGS' if category.empty?
            # Modifier bitmask + a dropdown index for the two mode-modifier
            # rows (WalkModifier/SprintModifier: ALT/SHIFT/CTRL/NONE).
            binding[:mods] = (binding[:mods] || 0).to_i
            binding[:mode_index] = case binding[:key].to_s
                                   when 'LeftAlt' then 0
                                   when 'LeftShift' then 1
                                   when 'LeftControl' then 2
                                   else 3
                                   end
            (groups[category] ||= []) << binding
          end
          groups.map { |title, rows| { title: title, bindings: rows } }
        end
      end
    end
  end
end