# Physics convention and sign rules

Single source of truth for reference frames, signs, and the current reduced
real-time model. Both the Haskell MathCore and the C++ OrniCore must conform.

Every entry carries a status marker:

- **REQUIRED** — settled owner requirement.
- **EVIDENCE** — owner's experimental observation; not yet encoded as data.
- **PROVISIONAL** — uncalibrated placeholder constant/formula.
- **TESTED** — asserted by an existing regression test.

## Servo Kestrel turn checks

The game uses forward X, right Y and up Z. At the center of mass a negative
X moment banks right, a positive Z moment yaws right and a positive Y moment
pitches down. Check these signs against the actual Chaos trajectory. In a
right turn the outside wing is the left wing. Its local velocity includes
the forward component of angular velocity crossed with the section's
position. A stationary bank alone does not create that speed difference.

The Kestrel's horizontal fan samples the wake at each patch of the rotated
fan. The solver applies pressure and circulation at those patch positions.
The visible fan follows the same normal. Positive bank and positive yaw on
the HUD are consistent even though the corresponding body moments have
opposite signs. A global moment inversion would reverse working axes.

To reproduce a roll-only turn, run the editor game on `/Engine/Maps/Entry`
with `-B2FFlightTest -B2FTestBirdModel=2 -B2FPhysicsHz=240`,
`-B2FAuditSpeed=8 -B2FAuditInitialSink=.55 -B2FAuditRamp=.25` and
`-B2FTailControlTrace`. Use `-B2FPoweredTurnTest -B2FAuditThrottle=.55`
for power and `-B2FGlideTurnTest -B2FAuditThrottle=0` for glide. Run both
signs of `-B2FAuditRoll=.12` with `-B2FAuditYaw=0`. Supply
`-B2FUseSavedFlightSettings -B2FFlightPreferences=<copied INI>` to replay
the same control curves, servo settings, mass, center of mass and tail trim.

The fixture releases the body at three seconds. Compare signed heading,
bank, sideways travel and altitude at equal elapsed time. The trace's
`meanU` gives the mean forward local airflow at the left and right wings.
Use the rate of change of `shoulders` for achieved stroke speed.
For sideslip use the velocity at the center of mass, adding
`angularVelocity x cgOffset` to the origin velocity before taking
`atan2(vy, hypot(vx, vz))`. The two airspeeds and the two stroke rates
measure different effects.

### December 18 free-flight measurements

On the copied 50 g Common Kestrel tune with 4.1 Hz base cadence and
-9.7 degrees fan trim, 12% roll and centered rudder produced the following
mirrored results from an 8 m/s release at 30 m.

| Condition | Elapsed free flight | Mean bank from second two | Heading change | Altitude at end |
| --- | ---: | ---: | ---: | ---: |
| 55% throttle | 5 s | +/-31.0 deg | +/-203.2 deg | 31.5 m |
| Glide | 7 s | +/-18.7 deg | +/-189.5 deg | 18.6 m |

In the powered right turn, mean forward local airflow from seconds one to
three was 5.44 m/s at the left wing and 5.08 m/s at the right. Mean absolute
shoulder rates were 288.9 and 289.1 degrees/s respectively. The ground track
had turned 93 degrees at three seconds. A one-second roll input followed by
centered controls also gave a 94.5-degree heading change over five seconds.

Roll no longer commands differential flap amplitude through the rudder
channel. Yaw input can still command bank through the shoulders and wing
warp. The elastic solve integrates each wing's displacement from its own
velocity. The progressive restoring spring stiffens as the membrane loads
up, and the joint limits constrain the actual velocity. The trailing vortex
on each side carries the span-averaged bound circulation. Local air convects
the wake, and the rotated lift vector supplies the vertical projection.

Over six prescribed cycles at 6 m/s, 4 degrees incidence to the flight path
and 55% throttle, the two wings together averaged +0.293 N forward. RMS
sideslip during seconds 0.25 to 3 of the powered 12% roll turn was 7.6
degrees. The prescribed 1 m/s sideslip regression still gives a 0.031 rad/s
roll-rate increment per step against its 0.050 rad/s threshold. The separate
2 Hz, 10-degree flap reference still differs in thrust sign at 8 m/s.

### Gearbox Kestrel split tail

Models 8 and 9 use the mesh root at body X = -0.209 m. Each side runs
0.217 m aft. The elevon starts halfway back. Its pitch hinge follows the
cant of that side. Half-widths at the root, hinge and trailing edge are
0.035, 0.0875 and 0.140 m. Two chord bands and two span cells on each
fixed and moving panel give 16 area-weighted patches. F5 reads the points
and forces used by the implicit solve. Each patch samples its own wake
and rotational airflow. The stabiliser follows the fixed mesh and mounting
trim enters the moving elevon.

Positive differential raises left incidence. Right yaw needs a leftward
tail force. The rudder mix changes sign through zero cant. In forward
attached flow a yaw command therefore banks into the turn on an anhedral
tail and initially banks away on a dihedral tail. Subsequent wing loads
determine the bank of the aircraft. Body attitude alone cannot reverse
these local control conventions.

The math-properties regression checks both yaw directions at +/-35 degrees
cant, 8 m/s forward speed, three body bank angles and a -7 degree gearbox
stroke-centre setting. The powered Unreal turn fixture tests trajectory
separately. Model 8 turned correctly both ways at 25% yaw and 55% power,
but exceeded 90 degrees mean bank. Model 9 missed the three-second lateral
travel threshold for both cant signs on its saved tune.

On the gearbox inverted V, yaw requests full differential elevon travel at
30 degrees of downward cant, fading to zero as the tail flattens. Each
patch contributes added-air inertia along its deflected normal at its own
lever arm from the CG. The geometry therefore affects roll and yaw during
acceleration as well as the steady aerodynamic moment.

On the December 25 model 9 setup (tail cant -39 degrees, 49-degree stroke
amplitude), test both yaw directions at 8 m/s, 55% throttle, 25% yaw
and zero roll input. With -4 degrees elevon trim, the -3 degree wing
stroke centre gave 15.1 m of lateral travel into either turn after three
seconds of steering. At -7 degrees it gave 10.0 m each way. Check attitude
and altitude alongside track: the -3 degree case climbed from 30 m to
about 62 m and the -7 degree case averaged 89 degrees of bank. The
power-off -7 degree case reached the ground. At the original +7.9 degree
wing centre the same -4 degree trim gave adverse mean bank. Treat the
trim and stroke centre as a tested pair.

## Reference frames

| Frame | Definition |
|---|---|
| Body | +x forward, +y right, +z up: Unreal's left-handed coordinate layout. Components are passed unchanged at the ABI. |
| Wing local (OrniCore) | x chordwise toward trailing edge, y root→tip, z wing normal. |

Units are SI everywhere internally. The Unreal boundary converts metres → cm.

## Sign conventions

- **Sweep** — positive = swept back, negative = swept forward.
  `sin(sweep)` therefore flips sign across zero sweep. **REQUIRED / TESTED**.
- **Crossflow `v_span`** — positive sweeps toward the tip, negative toward the
  root. Reverses with sweep sign. **EVIDENCE / TESTED** (both cores).
- **Angle of attack** — `alpha = twist + atan2(-v_normal, v_chord)`. Positive
  alpha produces lift in +z. **PROVISIONAL**.
- **Lift** — perpendicular to the local planar flow, +z for positive alpha.
- **Drag** — opposes the local planar flow (dissipative, does negative work).
- **Separation `f ∈ [0,1]`** — 0 attached, 1 separated, continuous per element.
  **REQUIRED** (partial stall).

## Reduced real-time model (current)

### Discretisation

- 16 spanwise strips. Haskell simulates two wings (full vehicle); C++
  `WingSimulation` simulates a single isolated wing as the research reference.
- Runtime Haskell geometry: 0.72 m half-span, chord 0.220 / 0.185 / 0.090 m
  at shoulder / elbow / tip, incidence 5° / 2° / −2°. Sweep is derived from
  the planform leading edge (about 15° inboard, 24° outboard).
  C++ research defaults are sweep 20° → 20°, twist 18° → 8°; the `first_flap`
  CLI overrides them. These models are not geometrically reconciled.

### Crossflow baseline

```
v_span = gain * sin(sweep) * |v_local| * F(phase)
```

- `gain = 0.32` — **PROVISIONAL**.
- `F(phase) = 0.65 + 0.35 * |sin(phase)|` — **PROVISIONAL**. Present in C++.
  Not yet applied in Haskell (see reconciliation table).
- `|v_local|` — local planar speed `hypot(v_chord, v_normal)`. **PROVISIONAL**.

### Stall / separation

```
f_target = smoothstep(stallAngle - 3°, stallAngle + 4°, |alpha| - dynamicDelay)
df/dt    = (f_target - f) / tau
tau      = 0.045 s separating, 0.090 s reattaching
```

- `stallAngle` depends on Reynolds number. **PROVISIONAL**.
- `dynamicDelay = clamp(-0.16, 0.16, 0.018 * dalpha/dt)`. **PROVISIONAL**.

### Force coefficients

```
Cl_attached   = clamp(2*pi*alpha, -1.9, 1.9)      (C++ clamps to 1.8)
Cl_separated  = 1.05 * sin(2*alpha)
Cl            = (1 - f) * Cl_attached + f * Cl_separated
                + rotational lift + LEV term        (Haskell only)
Cd_attached   = 0.025 + induced                     (induced = Cl^2 / (pi*0.82*AR))
Cd_separated  = 0.20 + 1.20 * sin^2(alpha)
Cd            = (1 - f) * Cd_attached + f * Cd_separated
```

All coefficients are **PROVISIONAL**; none are calibrated against experiment.

### Transport

Upwind advection + mild diffusion couple adjacent strips. Direction is the
sign of `v_span` (i.e. the sign of local sweep). **PROVISIONAL**.

## Reconciliation status (Haskell ↔ C++)

| Concern | Haskell | C++ | Decision |
|---|---|---|---|
| Crossflow phase factor `F` | absent | `0.65+0.35·|sin φ|` | use `F` in both |
| Load/transport ordering | loads then transport | transport then loads | transport first (C++) |
| Transport speed source | body speed | local planar speed | local planar speed |
| Diffusion `dt`/`dr` scaling | constant 0.018 | constant 0.018 | make `dt`,`dr` dependent |
| Reverse flow | signed section velocity, dissipative drag | chord clamped positive | C++ research core still needs reconciliation |
| Airspeed source | body velocity | fixed `forwardAirspeedMS` | vehicle body velocity |

## Flight stability correction (2026-09-24)

The runtime firmware path now uses the section velocity **through the air**:

```
sectionVelocity = bodyVelocity + cross(omega, position) + flapVelocity
v_chord = sectionVelocity.x
v_normal = dot(sectionVelocity, wingNormal)
v_span = dot(sectionVelocity, spanAxis)
```

`wingNormal` and `spanAxis` rotate with the flap. With normalized planar flow
`(u,w)`, the implemented force pair is `Fx = -D*u - L*w`, `Fn = -D*w + L*u`.
The lift direction is perpendicular to section motion; drag removes energy.
The native regression checks all 27 combinations of (-5, 0, +5) m/s on the
three body axes, including diagonal and reverse flow.

The former negation of body vertical velocity made drag accelerate a falling
bird. The explicit finite-difference added-mass term also amplified acceleration
and ground-contact impulses. It is now omitted pending an implicit fluid/body
inertia solve; this reduces physical completeness but removes an artificial
energy source. Servo backdrive has finite response time, a speed limit and
mechanical travel limits of +/-80 degrees. The battery model limits its assumed
two-servo stall current to 10 A. These actuator constants remain provisional.

`Native/tests/flight_regression.py` exercises the actual shared library with
passivity checks and gravity/contact feedback. It runs three 60-second level-body
trajectories with measurements held at 30, 60 and 144 Hz. This is separate from
Unreal's six-component rigid-body and contact integration.

The current playable Unreal mode applies native aerodynamic forces directly,
with Chaos gravity and contact. The earlier velocity/altitude compensator,
attitude torque and rotation locks have been removed. There is no direct
control torque or generic angular damping. RC inputs move wing and tail
actuators; airflow and force lever arms determine the motion.
Both linear and angular state are predicted between the native 240 Hz evaluations,
then mean loads are submitted once per game frame to Chaos. This avoids holding
angular-rate feedback constant across a whole low-rate rendering frame.
Chaos remains authoritative for the actual body and contacts.

The wing now includes **PROVISIONAL**, quasi-static passive feathering:

```
feather = (0.55 + 0.20 * spanFraction)
          * atan2(radius * strokeRate, max(1.5, abs(v_chord)))
alpha = geometricIncidence + aeroelasticTwist + feather
        + atan2(-v_normal, v_chord)
```

This follows the flap-induced inflow, reducing excessive incidence during the
stroke. It vanishes at zero flap rate. It is a prescribed approximation, not a
solved torsional dynamic model. Section lift remains perpendicular to section
motion and drag remains dissipative; there is no added lift/thrust multiplier.

The native firmware vehicle profile now mixes throttle into both amplitude and
cadence (0.5–3.2 Hz). The game selects a provisional 1200°/s, 8 N·m hinge actuator
and an 11.1 V, 1.3 Ah battery with 0.08 ohm internal resistance. These are
vehicle-side linkage/actuator parameters, not a verified commercial servo rating.
Only opposing hinge load reduces tracking speed; overload still backdrives the
wing. ABI v2 layout remains unchanged. The mixer now includes complete wing
position commands in glide/flapping, rudder amplitude differential and opposite
aileron stroke/return timing. It is a simulator extension of the firmware port.
See [RC controls](rc-controls.md) for mappings, tests and limits;
the [wing-powered flight report](wing-powered-flight.md) describes the earlier
attitude-assisted revision, and
the earlier stability report (intern: flight-stability-2026-09-24.md) records the
superseded altitude-assisted trainer.

Section pitching moment uses the conventional positive-nose-up sign; its body
axial component is `My = -sectionMoment` in the +x forward,+y right,+z up layout.
The scalar moment keeps its original sign for aeroelastic twist. Positive
logical pitch requests nose-up (-My), positive yaw nose-right (+Mz), positive
roll right-bank (-Mx). These signs are checked against native force responses.

The horizontal/vertical tail uses local flow `v + omega cross r` at a 0.48 m
aft lever. Lift is perpendicular to planar flow, drag opposes it. Its polar,
areas (0.045/0.020 m2), incidence (-2 degrees horizontal) and deflection limits
are provisional. This supplies physical pitch/yaw damping without a controller.

Outstanding research work: implicit added mass, tail/wing calibration across flow regimes,
calibrated motor/servo/linkage data, full pitch/roll trim, cross-core reconciliation
and aerodynamic comparison with measured experiments. The legacy `stepVehicle`
oscillator still flaps at zero throttle; the runtime `stepFirmwareVehicle` uses
firmware glide mode and holds neutral at zero throttle.