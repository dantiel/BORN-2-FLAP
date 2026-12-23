/* -------------------------------------------------------------------------
 * Born2Flap free-wake Biot-Savart batch kernel.
 *
 * Computes the wake-induced air velocity at *np* probe points from *nv*
 * closed vortex loops in ONE pass over the loop data. This replaces the
 * previous 33 individual scalar scans (16 strips/left + 16 strips/right + 1
 * tail), each of which re-walked every loop. Two wins compound:
 *
 *   1. Single pass: the loop geometry is read once instead of np times.
 *   2. Flat SoA memory: the inner loop touches contiguous doubles, not the
 *      boxed Haskell [Vec3] corner list the scalar kernel chased through.
 *
 * Bit-exactness: this is the SAME Rosenhead-core Biot-Savart segment
 * arithmetic as Born2Flap.Math.Wake (segContrib#/vortexAdd#), with the SAME
 * accumulation grouping -- per point, loops in ascending order; per loop, the
 * segment terms are summed into a LOCAL zero accumulator that is then added
 * to the point total. The only reordering is the loop-nest (vortex-major vs
 * point-major), which does not change any per-point partial sum. Compiled
 * without -ffast-math so IEEE double ops match GHC's Double# ops.
 *
 * AVX2 path: when __AVX2__ is defined, points are processed four at a time
 * inside each loop (three __m256d accumulators, one per component, each lane
 * holding one probe). Segment geometry (a, b, r0, reg, core2, g) is loaded
 * once and broadcast to all four lanes. No FMA is used, so lane arithmetic is
 * bit-identical to the scalar path; far-field rejection is a per-lane mask
 * applied at write-back.
 * ------------------------------------------------------------------------- */
#include <stdint.h>
#include <stddef.h>
#include <math.h>

#if defined(__AVX2__)
#include <immintrin.h>
#define B2F_WAKE_HAS_AVX2 1
#endif

static const double B2F_PI = 3.14159265358979323846264338327950288;

/* Scalar contribution of one closed loop at one probe point, accumulated into
 * out[3]. Identical arithmetic to Wake.vortexAdd#. */
static void b2f_wake_batch_point(
    const double* cp, int32_t ncorner, int32_t closed,
    double g, double core2, double cx, double cy, double cz, double cu,
    double px, double py, double pz, double* out)
{
    const double dx = px - cx, dy = py - cy, dz = pz - cz;
    const double d2 = dx*dx + dy*dy + dz*dz;
    if (d2 > cu || ncorner < 2) {
        return;
    }

    const int32_t ns = closed ? ncorner : (ncorner - 1);
    double lvx = 0.0, lvy = 0.0, lvz = 0.0;
    for (int32_t s = 0; s < ns; ++s) {
        const int32_t sn = closed ? ((s + 1) % ncorner) : (s + 1);
        const double ax = cp[s*3+0], ay = cp[s*3+1], az = cp[s*3+2];
        const double bx = cp[sn*3+0], by = cp[sn*3+1], bz = cp[sn*3+2];

        const double r0x = bx - ax, r0y = by - ay, r0z = bz - az;
        const double reg = core2 * (r0x*r0x + r0y*r0y + r0z*r0z);
        const double r1x = px - ax, r1y = py - ay, r1z = pz - az;
        const double r2x = px - bx, r2y = py - by, r2z = pz - bz;
        const double crx = r1y*r2z - r1z*r2y;
        const double cry = r1z*r2x - r1x*r2z;
        const double crz = r1x*r2y - r1y*r2x;
        const double denom = crx*crx + cry*cry + crz*crz + reg;
        const double d1  = 1.0 / sqrt(r1x*r1x + r1y*r1y + r1z*r1z + core2);
        const double d2s = 1.0 / sqrt(r2x*r2x + r2y*r2y + r2z*r2z + core2);
        const double dirx = r1x*d1 - r2x*d2s;
        const double diry = r1y*d1 - r2y*d2s;
        const double dirz = r1z*d1 - r2z*d2s;
        const double dot  = r0x*dirx + r0y*diry + r0z*dirz;
        const double maxden = (denom <= 1.0e-20) ? 1.0e-20 : denom;
        const double k = g * dot / maxden;
        lvx += k * crx;
        lvy += k * cry;
        lvz += k * crz;
    }
    out[0] += lvx;
    out[1] += lvy;
    out[2] += lvz;
}

/* -------------------------------------------------------------------------
 * b2f_wake_batch
 *
 *   corners  : flat (x,y,z) of every corner of every loop, concatenated.
 *   off      : off[i]  = start index (in Vec3 units) of loop i's corners.
 *   cnt      : cnt[i]  = number of corners in loop i.
 *   gamma    : gamma[i]  (circulation, m2/s).
 *   core     : core[i]   (Rosenhead core radius, m).
 *   age      : age[i]    (loop age, s).
 *   centre   : centre[i*3 .. i*3+2]  (bounding centre, precomputed).
 *   cutoff2  : cutoff2[i]  ((farFieldCutoff * boundsRadius)^2, precomputed).
 *   nv       : loop count.
 *   points   : points[p*3 .. p*3+2]  (probe positions).
 *   np       : probe count.
 *   out      : out[p*3 .. p*3+2]  (written; total induced velocity, zeroed
 *              internally before accumulation).
 * ------------------------------------------------------------------------- */
void b2f_wake_batch(
    const double* corners, const int32_t* off, const int32_t* cnt,
    const int32_t* closed,
    const double* gamma, const double* core, const double* age,
    const double* centre, const double* cutoff2, int32_t nv,
    const double* points, int32_t np, double* out)
{
    const double fourPi = 4.0 * B2F_PI;

    for (int32_t p = 0; p < np * 3; ++p) {
        out[p] = 0.0;
    }

    for (int32_t v = 0; v < nv; ++v) {
        const double g     = gamma[v] / fourPi;
        const double core2 = core[v] * core[v] + 4.0 * 0.002 * age[v];
        const double cx = centre[v*3+0], cy = centre[v*3+1], cz = centre[v*3+2];
        const double cu = cutoff2[v];
        const int32_t ncorner = cnt[v];
        const int32_t cl = closed[v];
        const int32_t ns = cl ? ncorner : (ncorner - 1);
        const double* cp = corners + (size_t)off[v] * 3;

        if (ncorner < 2) {
            continue; /* degenerate loop (0/1 corners) contributes nothing */
        }

#if defined(B2F_WAKE_HAS_AVX2)
        const __m256d vg     = _mm256_set1_pd(g);
        const __m256d vcore2 = _mm256_set1_pd(core2);
        const __m256d vcx    = _mm256_set1_pd(cx);
        const __m256d vcy    = _mm256_set1_pd(cy);
        const __m256d vcz    = _mm256_set1_pd(cz);
        const __m256d vcu    = _mm256_set1_pd(cu);
        const __m256d vfloor = _mm256_set1_pd(1.0e-20);

        int32_t p = 0;
        for (; p + 3 < np; p += 4) {
            const __m256d vpx = _mm256_setr_pd(points[(p+0)*3+0], points[(p+1)*3+0],
                                               points[(p+2)*3+0], points[(p+3)*3+0]);
            const __m256d vpy = _mm256_setr_pd(points[(p+0)*3+1], points[(p+1)*3+1],
                                               points[(p+2)*3+1], points[(p+3)*3+1]);
            const __m256d vpz = _mm256_setr_pd(points[(p+0)*3+2], points[(p+1)*3+2],
                                               points[(p+2)*3+2], points[(p+3)*3+2]);

            const __m256d dx = _mm256_sub_pd(vpx, vcx);
            const __m256d dy = _mm256_sub_pd(vpy, vcy);
            const __m256d dz = _mm256_sub_pd(vpz, vcz);
            const __m256d d2 = _mm256_add_pd(
                _mm256_add_pd(_mm256_mul_pd(dx, dx), _mm256_mul_pd(dy, dy)),
                _mm256_mul_pd(dz, dz));
            const __m256d keep = _mm256_cmp_pd(d2, vcu, _CMP_LE_OQ);
            if (_mm256_movemask_pd(keep) == 0) {
                continue; /* all four probes are far from this loop */
            }

            __m256d accx = _mm256_setzero_pd();
            __m256d accy = _mm256_setzero_pd();
            __m256d accz = _mm256_setzero_pd();

            for (int32_t s = 0; s < ns; ++s) {
                const int32_t sn = cl ? ((s + 1) % ncorner) : (s + 1);
                const double ax = cp[s*3+0], ay = cp[s*3+1], az = cp[s*3+2];
                const double bx = cp[sn*3+0], by = cp[sn*3+1], bz = cp[sn*3+2];

                const double r0x = bx - ax, r0y = by - ay, r0z = bz - az;
                const double reg = core2 * (r0x*r0x + r0y*r0y + r0z*r0z);
                const __m256d vr0x = _mm256_set1_pd(r0x);
                const __m256d vr0y = _mm256_set1_pd(r0y);
                const __m256d vr0z = _mm256_set1_pd(r0z);
                const __m256d vreg = _mm256_set1_pd(reg);
                const __m256d vax  = _mm256_set1_pd(ax);
                const __m256d vay  = _mm256_set1_pd(ay);
                const __m256d vaz  = _mm256_set1_pd(az);
                const __m256d vbx  = _mm256_set1_pd(bx);
                const __m256d vby  = _mm256_set1_pd(by);
                const __m256d vbz  = _mm256_set1_pd(bz);

                const __m256d r1x = _mm256_sub_pd(vpx, vax);
                const __m256d r1y = _mm256_sub_pd(vpy, vay);
                const __m256d r1z = _mm256_sub_pd(vpz, vaz);
                const __m256d r2x = _mm256_sub_pd(vpx, vbx);
                const __m256d r2y = _mm256_sub_pd(vpy, vby);
                const __m256d r2z = _mm256_sub_pd(vpz, vbz);

                const __m256d crx = _mm256_sub_pd(_mm256_mul_pd(r1y, r2z), _mm256_mul_pd(r1z, r2y));
                const __m256d cry = _mm256_sub_pd(_mm256_mul_pd(r1z, r2x), _mm256_mul_pd(r1x, r2z));
                const __m256d crz = _mm256_sub_pd(_mm256_mul_pd(r1x, r2y), _mm256_mul_pd(r1y, r2x));

                const __m256d denom = _mm256_add_pd(
                    _mm256_add_pd(_mm256_add_pd(_mm256_mul_pd(crx, crx), _mm256_mul_pd(cry, cry)),
                                  _mm256_mul_pd(crz, crz)),
                    vreg);

                const __m256d d1 = _mm256_div_pd(
                    _mm256_set1_pd(1.0),
                    _mm256_sqrt_pd(_mm256_add_pd(
                        _mm256_add_pd(_mm256_add_pd(_mm256_mul_pd(r1x, r1x), _mm256_mul_pd(r1y, r1y)),
                                      _mm256_mul_pd(r1z, r1z)),
                        vcore2)));
                const __m256d d2s = _mm256_div_pd(
                    _mm256_set1_pd(1.0),
                    _mm256_sqrt_pd(_mm256_add_pd(
                        _mm256_add_pd(_mm256_add_pd(_mm256_mul_pd(r2x, r2x), _mm256_mul_pd(r2y, r2y)),
                                      _mm256_mul_pd(r2z, r2z)),
                        vcore2)));

                const __m256d dirx = _mm256_sub_pd(_mm256_mul_pd(r1x, d1), _mm256_mul_pd(r2x, d2s));
                const __m256d diry = _mm256_sub_pd(_mm256_mul_pd(r1y, d1), _mm256_mul_pd(r2y, d2s));
                const __m256d dirz = _mm256_sub_pd(_mm256_mul_pd(r1z, d1), _mm256_mul_pd(r2z, d2s));

                const __m256d dot = _mm256_add_pd(
                    _mm256_add_pd(_mm256_mul_pd(vr0x, dirx), _mm256_mul_pd(vr0y, diry)),
                    _mm256_mul_pd(vr0z, dirz));

                const __m256d maxden = _mm256_max_pd(vfloor, denom);
                const __m256d k = _mm256_div_pd(_mm256_mul_pd(vg, dot), maxden);

                accx = _mm256_add_pd(accx, _mm256_mul_pd(k, crx));
                accy = _mm256_add_pd(accy, _mm256_mul_pd(k, cry));
                accz = _mm256_add_pd(accz, _mm256_mul_pd(k, crz));
            }

            /* Mask out far probes before adding to the running point totals. */
            const __m256d zero = _mm256_setzero_pd();
            accx = _mm256_blendv_pd(zero, accx, keep);
            accy = _mm256_blendv_pd(zero, accy, keep);
            accz = _mm256_blendv_pd(zero, accz, keep);

            /* out is AoS (x,y,z interleaved); store via per-lane scalar adds
             * to preserve the point-major accumulation order. */
            double tx[4], ty[4], tz[4];
            _mm256_storeu_pd(tx, accx);
            _mm256_storeu_pd(ty, accy);
            _mm256_storeu_pd(tz, accz);
            for (int32_t l = 0; l < 4; ++l) {
                out[(p+l)*3+0] += tx[l];
                out[(p+l)*3+1] += ty[l];
                out[(p+l)*3+2] += tz[l];
            }
        }

        /* scalar tail for the remaining <4 points */
        for (; p < np; ++p) {
            b2f_wake_batch_point(cp, ncorner, cl, g, core2, cx, cy, cz, cu,
                                  points[p*3+0], points[p*3+1], points[p*3+2],
                                  &out[p*3+0]);
        }
#else
        for (int32_t p = 0; p < np; ++p) {
            b2f_wake_batch_point(cp, ncorner, cl, g, core2, cx, cy, cz, cu,
                                  points[p*3+0], points[p*3+1], points[p*3+2],
                                  &out[p*3+0]);
        }
#endif
    }
}