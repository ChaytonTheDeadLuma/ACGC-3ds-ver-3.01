# Train-scene crash — root-cause analysis (static, no emulator)

## Status
- **Crash is contained** by guards committed in `a462af1` (game now enters the scene).
- This doc is the investigation into the **real root cause**, so the guards can be
  replaced by a proper fix and actors render fully. Done by static reading only
  (no Azahar / no hardware run this session).

## Confirmed mechanism (from the live GDB watchpoint on `ZeroVec`)
```
(too many) Actor_draw calls
  -> each calls LightsN_disp_BG, emitting (diffuse_count+1) gSPLight (G_MOVEMEM/0xDC)
     commands into the BG light buffer  sys_dynamic.new0[512] / new1[256]
  -> cursor (THA_GA head_p, NO bounds check in NOW_DISP) runs past sys_dynamic
  -> tramples the .bss globals right after it:  ZeroVec, then Matrix_now (0x015e8f68)
  -> matrix code dereferences garbage Matrix_now (0xdc080a8a) -> ARM11 data abort
     (hardware) / spin-hang (Azahar)
```
Corruptor caught red-handed at `LightsN_disp_BG+124` (`str r3,[lr]`, `lr`=0x015e8f60),
backtrace `LightsN_disp_BG <- Actor_info_draw_actor <- play_main`.

The stomped words are valid `gSPLight` commands `{0xdc08_NN_0a, 0x015d0xxx}` with the
light index `NN` cycling `06,09,0c,0f,12` (≈5 lights) then repeating — i.e. **valid
per-call counts, but far too many calls**. Total ≈ 790 Gfx written vs the 512 capacity
of `new0` (≈ 130 lit-actor draws at ~6 cmds each).

## Why it overflows = (actors drawn) × (lights per actor) > 512
Two independent multipliers, both higher on the port than on GC:

### Multiplier 1 — actors drawn (culling)
`Actor_info_draw_actor` draws an actor only if `Actor_cull_check` set `NO_CULL`
(frustum test in `Actor_draw_actor_no_culling_check2`, m_actor.c). That test uses
`play->projection_matrix` (built m_play.c:640 via `Matrix_MtxtoMtxF`, which DOES have a
correct `TARGET_PC` little-endian branch — projection itself is probably fine).

BUT with `PC_ENHANCEMENTS` (defined for the 3DS build) the width edge is widened:
```c
x_edge = (g_pc_window_w/g_pc_window_h) / (PC_GC_WIDTH/PC_GC_HEIGHT)
       = (400/240) / (640/480) = 1.25      // 3DS top screen 5:3 vs GC 4:3
```
So the cull frustum is **25% wider than GC** → ~25% more actors pass and draw.
`draw_chk_proc = none_proc1` (m_play.c:494) is a no-op, so culling is the only gate.

### Multiplier 2 — lights per actor (BOUNDED — not the main driver)
`Actor_draw` → `LightsN_list_check(lights, play->global_light.list, ...)` adds nearby
point lights. This is **bounded**: the global list is backed by a fixed 32-entry buffer
(`Light_buffer.lights[32]`, m_lights.c) and `diffuse_count` is capped at 7. So ~5/actor
is legit, and per-actor lights cannot be the runaway factor. => **the overflow is
dominated by the number of actors drawn (~130), not lights per actor.**

`new0`=512 / ~6 per actor ≈ **85 actors** before overflow. ~130 drawn → overflow.
Widescreen (1.25×) explains part of the excess; the remaining ~1.2× is either a genuinely
dense town scene the GC buffer wouldn't hit, or the port draws more actors than GC
(cull/list discrepancy). **Actor count is the lever to investigate**, since lights/actor
is bounded.

## UPDATE — actor-system code verified CORRECT (circular-list ruled out statically)
Read the full spawn/link/init/reset path:
- `Actor_init_actor_class` (m_actor.c:688) starts with `mem_clear(actor, class_size, 0)`
  — the actor struct is fully zeroed, so `next_actor`/`prev_actor` start NULL.
- `Actor_info_part_new`/`Actor_info_part_delete` are correct doubly-linked-list head
  insert / unlink. No double-add path (each make_actor allocates a fresh actor).
- `Actor_info_make_actor` caps creation at `mAc_MAX_ACTORS = 200` and (TARGET_PC) SKIPS
  stubbed/NULL-profile actors — so the port has FEWER real actors than GC, not more.
- `Actor_info_ct` does `bzero(actor_info, ...)` — the list is fully reset per scene, so
  no cross-scene accumulation.
=> No static path produces a corrupt/circular `next_actor`. **Hypothesis 2 is unlikely.**

The overflow (~795 BG light Gfx vs 512 capacity) exceeds even the 4:3-equivalent
(~636 = 795/1.25), so **widescreen cull-widening alone doesn't explain it** — the port
is emitting more BG light Gfx than the GC buffer holds for some reason not visible
statically. Could be: more actors pass cull than on GC, higher diffuse_count, or the
scene genuinely denser than GC's equivalent. **This is the open question; it needs a
runtime count compared against the desktop build (which works).**

## Ranked hypotheses
1. **Dense scene + GC-sized buffer + widescreen cull-widening tips it over.**
   Most consistent with the data (valid counts, many distinct light ptrs). Fix = enlarge
   the BG buffers and/or stop widening the cull on 3DS.
2. **Corrupt/circular actor list (`next_actor`) or `global_light.list`** → repeated draws.
   Not ruled out: the stomped light-data pointers sit in a small range (0x015d02xx–04xx),
   which *could* mean few LightsN reused (i.e. few actors drawn repeatedly). Needs runtime
   to distinguish from "many distinct actors."

## Verify next session (needs a run — instrument, dump to sdmc:)
Add temporary counters in `Actor_info_draw_actor` and dump once per frame:
- `n_draw` = number of `Actor_draw` calls this frame (per part and total).
- `n_distinct` = distinct `actor` pointers seen (detect circular list: if the loop
  revisits a pointer, it's circular → corrupt `next_actor`).
- total BG light Gfx emitted = `(new0 head_p - new0 base)`.
- length of `play->global_light.list` (walk it with a cap; if it doesn't terminate, the
  light list is corrupt).
Compare with the same scene on the **desktop** build (which works) to see whether the
port draws more actors than desktop for the same scene.

## Candidate fixes (in order of preference)
1. **Bound the cull frustum to GC 4:3 on 3DS** (gate the `PC_ENHANCEMENTS` `x_edge`
   widening, or scale render not cull). Restores GC actor count → fits the GC buffer.
   Cleanest if hypothesis 1.
2. **Enlarge `NEW0_SIZE`/`NEW1_SIZE`** (and check they still match the decomp/GC originals
   in `include/sys_dynamic.h` — the active block is the "new" AC layout; confirm 512/256
   weren't shrunk by the port). Low-risk if memory allows (+~tens of KB of .bss).
3. If runtime shows a **circular `next_actor`/`global_light.list`**, fix the actor/light
   *spawn/link* on the port (the true bug) — the guards become unnecessary.

## Keep regardless
The committed guards (`a462af1`) — light-buffer room check, actor-loop cap, skeleton
joint bound — are correct defensive checks (never affect well-formed data) and should
stay as belt-and-suspenders even after the root fix.

## Key addresses (this build)
- `Matrix_now` .bss global: `0x015e8f68`  (watch `ZeroVec` at `0x015e8f60` — never
  written by normal code, so a watchpoint there catches any overflow corruptor cleanly).
- `sys_dynamic`: `0x015c8a80`, size `0x20404`, end-magic ~`0x015e8e80` (should read 0x5678).
- `LightsN_disp_BG` `0x002d2cXX`; `Actor_info_draw_actor` `0x00276xxx`.
