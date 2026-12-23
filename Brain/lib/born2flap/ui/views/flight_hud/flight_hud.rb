# frozen_string_literal: true

module Born2Flap
  module UI
    module Views
      # The glass cockpit — the semantic *authoring* source of the flight HUD.
      #
      # This is the same screen ABorn2FlapFlightHUD builds natively in C++ (see
      # Unreal/Born2Flap/Source/Born2Flap/UI/Born2FlapFlightHUD.cpp). The Brain
      # owns it here as a view controller: `cockpit.umghaml` is the structure,
      # `cockpit.umgss` the presentation tokens (resolved by Born2FlapUiTheme.h).
      # One controller, many faces + several endpoints:
      #
      #   render(:cockpit)  — the full glass cockpit
      #   render(:minimal)  — a bare altitude strip (no theme)
      class FlightHud < ViewController
        view :cockpit, template: "cockpit.umghaml", theme: "cockpit.umgss"
        view :minimal, template: "minimal.umghaml"
        view :actions, template: "actions.umghaml"

        # Ruby sugar: resolve locals for each endpoint, with defaults so
        # `render` works without telemetry (the static "ready" HUD).
        def cockpit_locals(locals = {})
          telemetry(locals)
        end

        def minimal_locals(locals = {})
          telemetry(locals)
        end

        # Mobile-only touch affordances (action bar + throttle lever). The view
        # itself is also gated on `is_mobile?` so a desktop render is a no-op.
        def actions_locals(locals = {})
          telemetry(locals).merge(
            throttle_raw: (locals[:latched_throttle] || 0.0).to_f,
            throttle_align: (locals[:mobile_throttle_stick] == 1) ? 'right' : 'left'
          )
        end

        private

        def telemetry(locals)
          climb = (locals[:climb] || 0).round(1)
          battery = (locals[:battery] || 100).round(1)
          wind_speed = (locals[:wind_speed] || 0).to_f
          wind_tone =
            if wind_speed < 0.5 then "good"
            elsif wind_speed < 4.0 then "info"
            elsif wind_speed < 8.0 then "normal"
            elsif wind_speed < 11.0 then "warn"
            else "danger"
            end
          wind_word =
            if wind_speed < 0.5 then I18n.t("wind.calm", lang: locals[:lang])
            elsif wind_speed < 4.0 then I18n.t("wind.breeze", lang: locals[:lang])
            elsif wind_speed < 8.0 then I18n.t("wind.windy", lang: locals[:lang])
            elsif wind_speed < 11.0 then I18n.t("wind.strong", lang: locals[:lang])
            else I18n.t("wind.storm", lang: locals[:lang])
            end
          {
            altitude: (locals[:altitude] || 0).round(1),
            climb: climb,
            climb_tone: climb > 0.4 ? "good" : (climb < -0.4 ? "warn" : "normal"),
            speed: (locals[:speed] || 0).round(1),
            # Flap cadence the pilot reads on the INSTRUMENTS panel (Hz).
            flap_hz: (locals[:flap_hz] || 0).to_f.round(1),
            battery: battery,
            battery_tone: battery > 50 ? "good" : (battery > 20 ? "warn" : "danger"),
            # Native HUD computes "4.18V × 3 = 12.5V"; the Brain accepts an
            # authored readout and falls back to the plain percent.
            battery_readout: locals[:battery_readout] || "#{battery.round}%",
            throttle: ((locals[:throttle] || 0) * 100).round(1),
            # Wind: the C++ host publishes the screen-space relative source
            # bearing (wind_arrow_angle) + horizontal speed; the Brain derives
            # the Beaufort word + tone for the readout.
            wind_speed: wind_speed.round(1),
            wind_angle: (locals[:wind_arrow_angle] || 0).to_f,
            wind_tone: wind_tone,
            wind_word: wind_word,
            status: locals[:status] || I18n.t("hud.ready", lang: locals[:lang]),
            reward_text: locals[:reward_text] || "",
            reward_alpha: (locals[:reward_alpha] || 0.0).to_f,
            camera_label: locals[:camera_label] || "",
            camera_toast_text: locals[:camera_toast_text] || "",
            camera_toast_alpha: (locals[:camera_toast_alpha] || 0.0).to_f,
            zoom_toast_text: locals[:zoom_toast_text] || "",
            zoom_toast_alpha: (locals[:zoom_toast_alpha] || 0.0).to_f,
            entry_toast_text: locals[:entry_toast_text] || "",
            entry_toast_alpha: (locals[:entry_toast_alpha] || 0.0).to_f,
            # Passed through for `- if is_mobile?` gating and the throttle lever's
            # corner (throttle stick side), both resolved on the actions view.
            is_mobile: locals[:is_mobile] ? true : false,
            mobile_throttle_stick: (locals[:mobile_throttle_stick] || 0).to_i
          }
        end
      end
    end
  end
end