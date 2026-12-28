/* PES6PORT — game functions the port can replace with hand-written C (docs/25 §3).
 *
 *   PES6_HOOK(name, program, address, what)
 *
 * For each line the recompiler (ALLEGREX_HOOKS, written by tools/names/tunables.py) makes the
 * function's entry check the pointer psp_hook_<name>: NULL runs the game's code as always; set
 * it to a C function and that runs instead, every way the game reaches the function (calls,
 * tail jumps, function pointers). psp_orig_<name>() is still the game's own code, to call from
 * the replacement. The replacement sees the game's registers in psp_cpu (arguments in
 * r[4..7] = $a0..$a3, result in r[2] = $v0) and its memory through pes6_game.h, and must leave
 * $sp and the callee-saved registers ($s0..$s7, $fp) as it found them, like any MIPS function.
 * Adding a line needs the C regenerated (tools/names/refresh.sh --code); the rules that use
 * these live in runtime/common/rules.c. Keep one macro per line. */

/* referee_frame (game.ovl) asks, in order, cause 1, foul_check, offside_check and
 * ball_out_or_goal; the first that returns non-zero has blown the whistle itself
 * (stoppage_start, docs/21 §0b). */
PES6_HOOK(offside_check, "game.ovl", 0x08FD4E08u, "referee: offside; returns != 0 when it whistled")
PES6_HOOK(foul_check, "game.ovl", 0x08FAEC18u, "referee: fouls; returns != 0 when it whistled")
PES6_HOOK(contact_ticket, "game.ovl", 0x08FAEC80u, "contact: fall ticket (port referee rules)")
PES6_HOOK(contact_resolver, "game.ovl", 0x08FB0B70u, "contact: force resolver (port referee rules)")

/* the shot's power (rec+0x4D, 0x80 full) grows by a fixed amount each step square is held: 0x20 while
 * the shot is queued, 0x10 while the kick winds up. Per step, so at 60 Hz twice as fast (rules.c) */
/* the same power at a corner or free kick (+8 or +0x10 a step; v0 = 1 kick now: released or full) and
 * a long throw-in (+0x10 a step with circle; v0 = 0 throw now) */
/* the controlled player's buttons from his pad, once a step: R pressed twice within the last 16 steps
 * (0x08A2FCCC + pad * 0x40) becomes R2 (controlled shot, slow dribble). 16 steps: 533 ms at 30 Hz, 267 at 60 */
PES6_HOOK(chara_command_from_pad_r2, "game.ovl", 0x08DBB530u, "pad: the player's buttons; R twice in 16 steps = R2")
/* "does he take the ball now?": the handler's own check, which would trap the held ball and cut the move */
PES6_HOOK(feint_trap, "game.ovl", 0x08F1ED38u, "dribble move: the player's own ball control check")
/* state 0x40's handler, the dribbling moves: written for 20-frame loops (rules.c: the rainbow flick is longer) */
PES6_HOOK(feint_state, "game.ovl", 0x08E5EFA0u, "dribble move: the state's handler")
/* the man's movement from the stick (speed, heading, run and turn motions), which state 0x40's handler asks to
 * take him when the stick is out: v0 != 0 = it took him and the move is over (rules.c: not during our moves) */
PES6_HOOK(chara_locomotion, "game.ovl", 0x08E14660u, "movement from the stick: run and turn")
/* the touch of a dribbling move (state 0x40): the handler calls it when the ball is within reach; speed and
 * direction from the player, then the trajectory is predicted (rules.c: the rainbow flick's launch) */
PES6_HOOK(feint_touch, "game.ovl", 0x08E358F8u, "dribble move: the touch of the ball")
/* the shot's kick: power rec+0x4D, motion and sheet in, the ball's speed (+0x50) and lift (+0x74) out */
PES6_HOOK(shot_kick, "game.ovl", 0x08EED288u, "shot: the kick (ball speed and lift from the power)")
/* (dir, speed): the screen fades by `speed` of 256 each step. The match passes 0x3C0 / clock_unit (the same
 * time at 60 Hz) or a fixed speed from 33 places (twice as fast at 60 Hz; rules.c) */
PES6_HOOK(screen_fade, "EBOOT.elf", 0x08820788u, "screen: fade in or out by a speed a step")

/* stadium visibility table (27 slots x 96 B, pointer at 0x089F5F6C): E000(slot, sub, value)
 * writes the category/subnode flag through 08815F6C when the model is loaded; in the minimal
 * 9583 the model pointer is null and the write is skipped, so p6mesh.c mirrors the calls for
 * the P6M stadium. E1A4 resets the table and the per-category flags to visible. */
PES6_HOOK(stadium_slot_subvis, "EBOOT.elf", 0x0882E000u, "stadium: slot subnode/category visibility (E000)")
PES6_HOOK(stadium_screen_step, "EBOOT.elf", 0x08831648u, "stadium: giant screen animation step (08831648)")
PES6_HOOK(stadium_slots_reset, "EBOOT.elf", 0x0882E1A4u, "stadium: 27-slot table init/reset (E1A4)")
PES6_HOOK(stadium_vis_restore, "EBOOT.elf", 0x0882DD84u, "stadium: all slots/subnodes visible before camera culling (DD84)")

/* renderer: draws one model instance (model, ?, 4x4 matrix) in a display list of its own,
 * run there and then; faces.c knows from it which player is being drawn */
PES6_HOOK(model_render, "EBOOT.elf", 0x08816418u, "renderer: one model instance")
/* renderer: draws a model hung from a player's node (a0 = model, a1 = instance, a2 = bone): his hair
 * among them. The loop at 0x08827124 calls it right after the node's model_render, so faces.c knows
 * whose it is and hides the game's hair under an imported one (docs/49) */
PES6_HOOK(model_render_attached, "EBOOT.elf", 0x08816384u, "renderer: a model hung from a player's node")
/* (model, instance): adds the instance's morph weights (floats at *(instance+0x18), one per target,
 * model+0x4C of them) to the model's vertices. Faces have 15, hands 9. model_render calls it; faces.c
 * reads the weights so an imported head makes the same gestures (docs/49) */
PES6_HOOK(model_morph, "EBOOT.elf", 0x088151A8u, "renderer: morph targets of a face or hand")

/* defaultdataset.ovl: builds the factory option-file data (players, teams, ...) over the loaded
 * one. Entering WIRELESS runs it (from 0x08968A74, scene 15) so both consoles play the factory
 * data; a mod version keeps its own instead (rules.c, docs/29 §5c) */
PES6_HOOK(of_default_build, "defaultdataset.ovl", 0x08D4EEA0u, "factory option-file data over the loaded one")

/* renderer: frustum tests of a model's bounding box (corners through a 4x4 matrix against w;
 * $v0 = 1 when it is all outside). They test the PSP's frame: rules.c widens them in x to the
 * wide match frame (docs/32 §13). 0x088135A4 takes the matrix at $a0; the other two find it in
 * the VFPU, M6 transposed (v56). */
PES6_HOOK(frustum_cull_box, "EBOOT.elf", 0x088135A4u, "renderer: bounding box outside the view?")
PES6_HOOK(frustum_cull_v56, "EBOOT.elf", 0x08813774u, "renderer: frustum test, matrix in v56")
PES6_HOOK(frustum_cull_pt, "EBOOT.elf", 0x08813934u, "renderer: frustum test of points, matrix in v56")

/* camera: the view matrix from the camera's eye (0x089F64E0) and target (0x089F64F0) with
 * mat4_look_at, each frame (camera_frame); rules.c moves the eye back for a wider match camera */
/* the ground layer drawn over the grass (team crests at the centre): P6VK takes its quads (p6vk3d.c) */
PES6_HOOK(layer2d_draw_c_part_088356EC, "EBOOT.elf", 0x088356ECu, "ground decals: team crests on the pitch")
PES6_HOOK(camera_build_view, "EBOOT.elf", 0x08839348u, "camera: view matrix from eye and target")

/* main loop, after scene_dispatch: camera_frame, then the frame callback list (sky, players,
 * shadows, 2D layers, HUD) and the screen fade. The draw half of a step; a rollback re-simulation
 * skips it (runtime/desktop/rbprobe.c PES6_RB_SKIPDRAW, docs/27 §11) */
PES6_HOOK(frame_callbacks_run, "EBOOT.elf", 0x0880497Cu, "main loop: camera and the frame's draw callbacks")

/* the tables by hair id / face id (kserv.c, docs/45): a custom player's hair is opaque and his face a
 * normal one. Only the calls at 0x08842080 (hair) and 0x089363BC / 0x089599FC (face) are changed */
PES6_HOOK(hair_transp, "EBOOT.elf", 0x0883F690u, "hair transparency from the player's structure")
PES6_HOOK(face_attr, "EBOOT.elf", 0x0883F640u, "face type from the player's structure")

/* the match camera's projection: reads the focal length (0x089D6590) and builds the two matrices from it.
 * rules.c scales it in a match for the PS2-wide view (the EBOOT patch "camara maxima" of PES-PSP) */
PES6_HOOK(camera_update_matrices, "EBOOT.elf", 0x0880C9C8u, "camera: projection and view-projection from the focal length")
PES6_HOOK(camera_set_view, "EBOOT.elf", 0x0880C988u, "camera: view matrix into the shadow register")

/* Master League: candidates for the players' growth (docs/46). Only logged (PES6_ML_LOG=1): they use the random
 * generator and mask 7-bit attributes; the log shows which of them run after a match or a matchday */
PES6_HOOK(ml_cand_6C438, "league_common.ovl", 0x08D6C438u, "ML candidate: 8 random draws, 21 attribute masks")
PES6_HOOK(ml_cand_6F318, "league_common.ovl", 0x08D6F318u, "ML candidate: 8 random draws, 27 attribute masks")
PES6_HOOK(ml_cand_6D9B0, "league_common.ovl", 0x08D6D9B0u, "ML candidate: 7 random draws")
PES6_HOOK(ml_cand_6B9B8, "league_common.ovl", 0x08D6B9B8u, "ML candidate: 3 random draws")

/* renderer: draws one chunk of a model block (a0 = block, a1 = chunk, a2 = visibility state); the loop at
 * 0x08816CE4 calls it only for the chunks that player shows. p6mbody.c learns from it which piece each
 * GE primitive belongs to (node +0x34, category +0x43) */
PES6_HOOK(body_chunk_draw, "EBOOT.elf", 0x08817034u, "renderer: one visible chunk of a model")
PES6_HOOK(player_parts, "EBOOT.elf", 0x08935CF0u, "player appearance: which body parts are visible")
/* the deformable hands (PS2 draws them, the PSP switches them off, docs/48): the near-state function
 * zeroes the two hand flags; the selector picks the fixed hand mesh 41-50 every frame (a0 = entity) */
PES6_HOOK(player_state_near, "EBOOT.elf", 0x08840618u, "player: near-level state (hand flags)")
PES6_HOOK(hand_select, "EBOOT.elf", 0x088485D4u, "player: picks the fixed hand mesh 41-50")

/* the eyes' look (0x088E4B3C): writes obj+0x28 from anim+0x20/+0x24 for the 23 charas whose level of
 * detail (obj+0x1BA) is 0. The PSP's closest level is 1; rules.c lets it through as PS2 does */
PES6_HOOK(eye_gaze, "EBOOT.elf", 0x088E4B3Cu, "players: eye movement (texture matrix of the eyes)")

/* the match's weather and light as the scene takes them: a0 0x089F5F70, a1 weather (0 clear, 1 rain,
 * 2 snow) 0x089F5F75, a2 and a3 the two after it. weather.c picks a winter exhibition's there */
PES6_HOOK(scene3d_set_flags, "EBOOT.elf", 0x088390A4u, "match: weather, night and crowd of the scene")

/* The PSP pad as the game's PS2-style report (a2 = 32 bytes: [2..3] the buttons, active low, [4] [5] the right
 * stick, [6] [7] the left). The PSP has no right stick and fakes L2 / R2 from the left; rules.c puts a gamepad's
 * real ones in (docs/54) */
PES6_HOOK(ctrl_read, "EBOOT.elf", 0x08994E68u, "pad: the PSP pad as a PS2 report")
/* Each pad's two stick vectors (0x090B4130 movement, 0x090B4110 the second one) from its analog stick Type through
 * the table at 0x09098F28 (3 rows x 8 slots). The PSP's Types 2 and 3 take the movement from the right stick and the
 * gestures from the left; rules.c restores the PS2 reading when a gamepad has a right stick (docs/54) */
PES6_HOOK(match_input_stick_dirs, "game.ovl", 0x08DBBEE0u, "match: each pad's stick vectors from its type")

/* a0 player: builds his drawn pose. It blends from the previous motion only if he is within 128 px of the middle of
 * the screen, or with [0x08A3D3BC] set; rules.c sets it into and out of a flick (docs/87) */
PES6_HOOK(chara_pose_build, "EBOOT.elf", 0x088E4E0Cu, "players: the drawn pose, with the blend between motions")
