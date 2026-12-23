# Fintas PES 2021: tipo -> animacion

Generado por `tools/pes2021_fintas.py`. V0..V3 = clase de velocidad; s = sector (0..17); (E) = espejada.

## Tipo 0x0F

- V0 (grupo 1138): s5,6 feint_nutmeg_0_4_045_in (E); s7 feint_nutmeg_0_4_022_in (E); s8,9 feint_nutmeg_0_4_000 (E); s10 feint_nutmeg_0_4_f022_in (E); s11,12 feint_nutmeg_0_4_f045_out (E)
- V1 (grupo 1140): s5,6 feintrun_nutmeg_3_4_045_in (E); s7 feintrun_nutmeg_3_4_022_in (E); s8,9 feintrun_nutmeg_3_4_000 (E); s10 feintrun_nutmeg_3_4_f022_out (E); s11,12 feintrun_nutmeg_3_4_f045_out (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x10

- V0 (grupo 1139): s5,6 feint_nutmeg_0_4_f045_out; s7 feint_nutmeg_0_4_f022_in; s8,9 feint_nutmeg_0_4_000; s10 feint_nutmeg_0_4_022_in; s11,12 feint_nutmeg_0_4_045_in
- V1 (grupo 1141): s5,6 feintrun_nutmeg_3_4_f045_out; s7 feintrun_nutmeg_3_4_f022_out; s8,9 feintrun_nutmeg_3_4_000; s10 feintrun_nutmeg_3_4_022_in; s11,12 feintrun_nutmeg_3_4_045_in
- V2: igual que V1
- V3: igual que V0

## Tipo 0x16

- V0 (grupo 1129): s3,4 feint_kickout_0_3_f090_y0_out_ver03; s5,6 feint_kickout_0_3_f045_y0_out_ver03; s7,8,9 feint_kickout_0_3_000_y0_toe_ver01; s10 feint_kickout_0_3_000_y0_toe_ver01 (E); s11,12 feint_kickout_0_3_f045_y0_out_ver03 (E); s13,14 feint_kickout_0_3_f090_y0_out_ver03 (E)
- V1: sin animaciones
- V2: sin animaciones
- V3: igual que V0

## Tipo 0x17

- V0 (grupo 1130): s3,4 feint_kickout_shoot_0_3_f090_y0_out_ver21; s5,6 feint_kickout_shoot_0_3_f045_y0_out_ver21; s7,8,9 feint_kickout_shoot_0_3_000_y0_out_ver21; s10 feint_kickout_shoot_0_3_000_y0_out_ver21 (E); s11,12 feint_kickout_shoot_0_3_f045_y0_out_ver21 (E); s13,14 feint_kickout_shoot_0_3_f090_y0_out_ver21 (E)
- V1: sin animaciones
- V2: sin animaciones
- V3: igual que V0

## Tipo 0x2D (comando 0x14)

- V0 (grupo 1153): s2,3,4 feint_roulette_0_3_f090; s5,6 feint_roulette_0_3_f045; s7,8,9,10 feint_roulette_0_3_000
- V1 (grupo 1155): s2,3,4 feintrun_roulette_3_3_f090; s5,6 feintrun_roulette_3_3_f045; s7,8,9,10 feintrun_roulette_3_3_000
- V2: igual que V1
- V3: igual que V0

## Tipo 0x2E (comando 0x14)

- V0 (grupo 1152): s7,8,9,10 feint_roulette_0_3_000 (E); s11,12 feint_roulette_0_3_f045 (E); s13,14,15 feint_roulette_0_3_f090 (E)
- V1 (grupo 1154): s7,8,9,10 feintrun_roulette_3_3_000 (E); s11,12 feintrun_roulette_3_3_f045 (E); s13,14,15 feintrun_roulette_3_3_f090 (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x2F

- V0 (grupo 1163): s7,8,9,10 feint_roulettesingle_0_3_000; s11,12 feint_roulettesingle_0_3_045; s13,14 feint_roulettesingle_0_3_090
- V1 (grupo 1165): s7,8,9,10 feintrun_roulettesingle_3_3_000; s11,12 feintrun_roulettesingle_3_3_045; s13,14 feintrun_roulettesingle_3_3_090
- V2: igual que V1
- V3: igual que V0

## Tipo 0x30

- V0 (grupo 1162): s3,4 feint_roulettesingle_0_3_090 (E); s5,6 feint_roulettesingle_0_3_045 (E); s7,8,9,10 feint_roulettesingle_0_3_000 (E)
- V1 (grupo 1164): s3,4 feintrun_roulettesingle_3_3_090 (E); s5,6 feintrun_roulettesingle_3_3_045 (E); s7,8,9,10 feintrun_roulettesingle_3_3_000 (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x31

- V0 (grupo 1112): s0,1,17 feint_kick_0_3_180_in_cruijff_ver12; s11,12 feint_kick_0_3_045_in_cruijff_ver12; s13,14 feint_kick_0_3_090_in_cruijff_ver12; s15,16 feint_kick_0_3_135_in_cruijff_ver12
- V1 (grupo 1114): s0,1,17 feintrun_kick_3_3_180_in_cruijff_ver2; s14,15,16 feintrun_kick_3_3_135_in_cruijff_ver2
- V2: igual que V1
- V3: igual que V0

## Tipo 0x32

- V0 (grupo 1111): s0,16,17 feint_kick_0_3_180_in_cruijff_ver12 (E); s1,2 feint_kick_0_3_135_in_cruijff_ver12 (E); s3,4 feint_kick_0_3_090_in_cruijff_ver12 (E); s5,6 feint_kick_0_3_045_in_cruijff_ver12 (E)
- V1 (grupo 1113): s0,16,17 feintrun_kick_3_3_180_in_cruijff_ver2 (E); s1,2,3 feintrun_kick_3_3_135_in_cruijff_ver2 (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x33

- V0 (grupo 1126): s13,14 feint_kick_0_3_090_in_vanpersie_ver2
- V1 (grupo 1128): s11,12 feintrun_kick_3_3_067_in_vanpersie_ver2
- V2: igual que V1
- V3: sin animaciones

## Tipo 0x34

- V0 (grupo 1125): s3,4 feint_kick_0_3_090_in_vanpersie_ver2 (E)
- V1 (grupo 1127): s5,6 feintrun_kick_3_3_067_in_vanpersie_ver2 (E)
- V2: igual que V1
- V3: sin animaciones

## Tipo 0x35 (comando 0x09, 0x29, 0x2A, 0x2B)

- V0 (grupo 1183): s8,9 feint_scissors_0_0_000_y0_ver03
- V1 (grupo 1185): s8,9 feintrun_scissors_3_3_000_y0_ver03
- V2: igual que V1
- V3 (grupo 1219): s1,2,3,4 feintslide090_sciout_3_3_slide_090_L (E); s5,6 feintslide045_sciout_3_3_slide_045_L (E); s11,12 feintslide045_sciout_3_3_slide_045_R; s13,14,15,16 feintslide090_sciout_3_3_slide_090_R

## Tipo 0x36 (comando 0x09, 0x29, 0x2A, 0x2B)

- V0 (grupo 1182): s8,9 feint_scissors_0_0_000_y0_ver03 (E)
- V1 (grupo 1184): s8,9 feintrun_scissors_3_3_000_y0_ver03 (E)
- V2: igual que V1
- V3 (grupo 1218): s1,2,3,4 feintslide090_sciout_3_3_slide_090_R (E); s5,6 feintslide045_sciout_3_3_slide_045_R (E); s11,12 feintslide045_sciout_3_3_slide_045_L; s13,14,15,16 feintslide090_sciout_3_3_slide_090_L

## Tipo 0x37 (comando 0x08)

- V0 (grupo 1175): s8,9 feint_scissorsin_0_0_000 (E)
- V1 (grupo 1177): s8,9 feintrun_stepover_3_2_000_y0_ver03 (E)
- V2: igual que V1
- V3 (grupo 1217): s1,2,3,4 feintslide090_sciin_3_3_slide_090_R (E); s5,6 feintslide045_sciin_3_3_slide_045_R (E); s11,12 feintslide045_sciin_3_3_slide_045_L; s13,14,15,16 feintslide090_sciin_3_3_slide_090_L

## Tipo 0x38 (comando 0x08)

- V0 (grupo 1174): s8,9 feint_scissorsin_0_0_000
- V1 (grupo 1176): s8,9 feintrun_stepover_3_2_000_y0_ver03
- V2: igual que V1
- V3 (grupo 1216): s1,2,3,4 feintslide090_sciin_3_3_slide_090_L (E); s5,6 feintslide045_sciin_3_3_slide_045_L (E); s11,12 feintslide045_sciin_3_3_slide_045_R; s13,14,15,16 feintslide090_sciin_3_3_slide_090_R

## Tipo 0x39 (comando 0x0B)

- V0 (grupo 1036): s0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17 feint_bodyfake_0_0_000_y0_ver03
- V1 (grupo 1038): s0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17 feintrun_bodyfake_3_3_000
- V2: igual que V1
- V3 (grupo 1213): s1,2,3,4 feintslide090_bodyfake_3_3_slide_090_L (E); s5,6 feintslide045_bodyfake_3_3_slide_045_L (E); s11,12 feintslide045_bodyfake_3_3_slide_045_R; s13,14,15,16 feintslide090_bodyfake_3_3_slide_090_R

## Tipo 0x3A (comando 0x0B)

- V0 (grupo 1035): s0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17 feint_bodyfake_0_0_000_y0_ver03 (E)
- V1 (grupo 1037): s0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17 feintrun_bodyfake_3_3_000 (E)
- V2: igual que V1
- V3 (grupo 1212): s1,2,3,4 feintslide090_bodyfake_3_3_slide_090_R (E); s5,6 feintslide045_bodyfake_3_3_slide_045_R (E); s11,12 feintslide045_bodyfake_3_3_slide_045_L; s13,14,15,16 feintslide090_bodyfake_3_3_slide_090_L

## Tipo 0x3B (comando 0x1B)

- V0 (grupo 1145): s11,12 feint_kick_000_0_3_045_onetime; s13,14 feint_kick_000_0_3_090_onetime; s15,16 feint_kick_000_0_3_135_onetime
- V1 (grupo 1147): s11,12 feintrun_onetime_3_3_045_y0_in_ver20; s13,14,15,16 feintrun_onetime_3_3_067_y0_in_ver20
- V2: igual que V1
- V3: igual que V0

## Tipo 0x3C (comando 0x1B)

- V0 (grupo 1144): s1,2 feint_kick_000_0_3_135_onetime (E); s3,4 feint_kick_000_0_3_090_onetime (E); s5,6 feint_kick_000_0_3_045_onetime (E)
- V1 (grupo 1146): s1,2,3,4 feintrun_onetime_3_3_067_y0_in_ver20 (E); s5,6 feintrun_onetime_3_3_045_y0_in_ver20 (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x3D

- V0 (grupo 1159): s2,3,4,5 feint_roulette_0_3_ribery_f090
- V1 (grupo 1161): s2,3,4,5 feintrun_roulette_3_3_ribery_f090
- V2: igual que V1
- V3: sin animaciones

## Tipo 0x3E

- V0 (grupo 1158): s12,13,14,15 feint_roulette_0_3_ribery_f090 (E)
- V1 (grupo 1160): s12,13,14,15 feintrun_roulette_3_3_ribery_f090 (E)
- V2: igual que V1
- V3: sin animaciones

## Tipo 0x3F (comando 0x11)

- V0 (grupo 1040): s0,17 feint_doubletouch_0_3_f180; s1,2 feint_doubletouch_0_3_f135; s3,4 feint_doubletouch_0_3_f090; s5,6 feint_doubletouch_0_3_f045; s7,8,9,10 feint_doubletouch_0_3_000; s11,12 feint_doubletouch_0_3_045_y0_ver03; s13,14 feint_doubletouch_0_3_090; s15,16 feint_doubletouch_0_3_135
- V1 (grupo 1042): s0,17 feintrun_doubletouch_3_3_f180; s1,2,3 feintrun_doubletouch_3_3_f135; s4 feintrun_doubletouch_3_3_f090; s5,6 feintrun_doubletouch_3_3_f045; s7,8,9,10 feintrun_doubletouch_1_3_000_y0_ver01; s11,12 feintrun_doubletouch_3_3_045; s13 feintrun_doubletouch_3_3_090; s14,15,16 feintrun_doubletouch_3_3_135
- V2: igual que V1
- V3: igual que V0

## Tipo 0x40 (comando 0x11)

- V0 (grupo 1039): s0,17 feint_doubletouch_0_3_f180 (E); s1,2 feint_doubletouch_0_3_135 (E); s3,4 feint_doubletouch_0_3_090 (E); s5,6 feint_doubletouch_0_3_045_y0_ver03 (E); s7,8,9,10 feint_doubletouch_0_3_000 (E); s11,12 feint_doubletouch_0_3_f045 (E); s13,14 feint_doubletouch_0_3_f090 (E); s15,16 feint_doubletouch_0_3_f135 (E)
- V1 (grupo 1041): s0,17 feintrun_doubletouch_3_3_f180 (E); s1,2,3 feintrun_doubletouch_3_3_135 (E); s4 feintrun_doubletouch_3_3_090 (E); s5,6 feintrun_doubletouch_3_3_045 (E); s7,8,9,10 feintrun_doubletouch_1_3_000_y0_ver01 (E); s11,12 feintrun_doubletouch_3_3_f045 (E); s13 feintrun_doubletouch_3_3_f090 (E); s14,15,16 feintrun_doubletouch_3_3_f135 (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x43

- V0 (grupo 1096): s8,9 feint_kick_0_0_000_sole
- V1 (grupo 1104): s8,9,12,13,14 feintrun_kick_3_0_090_in_ver2
- V2 (grupo 1108): s8,9 feintrun_kick_4_0_090_in_ver2; s15,16 feintrun_kick_4_0_135_in
- V3: igual que V0

## Tipo 0x44

- V0 (grupo 1095): s8,9 feint_kick_0_0_000_sole (E)
- V1 (grupo 1103): s3,4,5,8,9 feintrun_kick_3_0_090_in_ver2 (E)
- V2 (grupo 1107): s1,2 feintrun_kick_4_0_135_in (E); s8,9 feintrun_kick_4_0_090_in_ver2 (E)
- V3: igual que V0

## Tipo 0x45 (comando 0x23)

- V0 (grupo 1199): s8,9 feint_shakefoot_0_0_000
- V1: sin animaciones
- V2: sin animaciones
- V3: sin animaciones

## Tipo 0x46 (comando 0x23)

- V0 (grupo 1198): s8,9 feint_shakefoot_0_0_000 (E)
- V1: sin animaciones
- V2: sin animaciones
- V3: sin animaciones

## Tipo 0x47

- V0 (grupo 1102): s0,1,2 feint_kick_0_3_f135_out_ver12; s3,4 feint_kick_0_3_f090_out_ver12; s5,6,7 feint_kick_0_3_f045_out_ver12; s8,9 feint_kick_0_3_000_out_ver12; s10,11,12 feint_kick_0_3_045_in_ver12; s13,14 feint_kick_0_3_090_in_ver12; s15,16,17 feint_kick_0_3_135_in_ver2
- V1 (grupo 1106): s0 feintrun_kick_3_3_f180_sole_ver2; s1,2,3 feintrun_kick_3_3_f135_out; s4,5 feintrun_kick_3_3_f067_y0_out_ver01; s6,7 feintrun_kick_3_3_f045_out; s8,9 feintrun_kick_3_3_000_out; s10,11 feintrun_kick_3_3_045_in_ver2; s12,13 feintrun_kick_3_3_067_in_ver2; s14,15,16 feintrun_kick_3_3_135_in; s17 feintrun_kick_3_3_180_in
- V2 (grupo 1110): s5,6,7 feintrun_kick_4_3_f045_out; s8,9 feintrun_kick_4_3_000_out; s10,11,12 feintrun_kick_4_3_045_in
- V3: igual que V0

## Tipo 0x48

- V0 (grupo 1101): s0,1,2 feint_kick_0_3_135_in_ver2 (E); s3,4 feint_kick_0_3_090_in_ver12 (E); s5,6,7 feint_kick_0_3_045_in_ver12 (E); s8,9 feint_kick_0_3_000_out_ver12 (E); s10,11,12 feint_kick_0_3_f045_out_ver12 (E); s13,14 feint_kick_0_3_f090_out_ver12 (E); s15,16,17 feint_kick_0_3_f135_out_ver12 (E)
- V1 (grupo 1105): s0 feintrun_kick_3_3_180_in (E); s1,2,3 feintrun_kick_3_3_135_in (E); s4,5 feintrun_kick_3_3_067_in_ver2 (E); s6,7 feintrun_kick_3_3_045_in_ver2 (E); s8,9 feintrun_kick_3_3_000_out (E); s10,11 feintrun_kick_3_3_f045_out (E); s12,13 feintrun_kick_3_3_f067_y0_out_ver01 (E); s14,15,16 feintrun_kick_3_3_f135_out (E); s17 feintrun_kick_3_3_f180_sole_ver2 (E)
- V2 (grupo 1109): s5,6,7 feintrun_kick_4_3_045_in (E); s8,9 feintrun_kick_4_3_000_out (E); s10,11,12 feintrun_kick_4_3_f045_out (E)
- V3: igual que V0

## Tipo 0x49 (comando 0x0A)

- V0 (grupo 1183): s8,9 feint_scissors_0_0_000_y0_ver03
- V1 (grupo 1185): s8,9 feintrun_scissors_3_3_000_y0_ver03
- V2: igual que V1
- V3: sin animaciones

## Tipo 0x4A (comando 0x0A)

- V0 (grupo 1182): s8,9 feint_scissors_0_0_000_y0_ver03 (E)
- V1 (grupo 1184): s8,9 feintrun_scissors_3_3_000_y0_ver03 (E)
- V2: igual que V1
- V3: sin animaciones

## Tipo 0x4B

- V0 (grupo 1187): s8,9 feint_scissors_0_0_000_y0_ver03
- V1 (grupo 1189): s8,9 sin nombre (#1903)
- V2: igual que V1
- V3 (grupo 1219): s1,2,3,4 feintslide090_sciout_3_3_slide_090_L (E); s5,6 feintslide045_sciout_3_3_slide_045_L (E); s11,12 feintslide045_sciout_3_3_slide_045_R; s13,14,15,16 feintslide090_sciout_3_3_slide_090_R

## Tipo 0x4C

- V0 (grupo 1186): s8,9 feint_scissors_0_0_000_y0_ver03 (E)
- V1 (grupo 1188): s8,9 sin nombre (#1903) (E)
- V2: igual que V1
- V3 (grupo 1218): s1,2,3,4 feintslide090_sciout_3_3_slide_090_R (E); s5,6 feintslide045_sciout_3_3_slide_045_R (E); s11,12 feintslide045_sciout_3_3_slide_045_L; s13,14,15,16 feintslide090_sciout_3_3_slide_090_L

## Tipo 0x4D

- V0 (grupo 1187): s8,9 feint_scissors_0_0_000_y0_ver03
- V1 (grupo 1189): s8,9 sin nombre (#1903)
- V2: igual que V1
- V3: sin animaciones

## Tipo 0x4E

- V0 (grupo 1186): s8,9 feint_scissors_0_0_000_y0_ver03 (E)
- V1 (grupo 1188): s8,9 sin nombre (#1903) (E)
- V2: igual que V1
- V3: sin animaciones

## Tipo 0x4F

- V0 (grupo 1072): s11,12 feint_elastico_0_3_045_out_in
- V1 (grupo 1074): s11,12 feintrun_elastico_3_3_045_out_in
- V2: igual que V1
- V3: igual que V0

## Tipo 0x50

- V0 (grupo 1071): s5,6 feint_elastico_0_3_045_out_in (E)
- V1 (grupo 1073): s5,6 feintrun_elastico_3_3_045_out_in (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x51

- V0 (grupo 1080): s5,6 feint_elastico_0_3_f045_in_out
- V1 (grupo 1082): s5,6 feintrun_elastico_3_3_f045_in_out
- V2: igual que V1
- V3: igual que V0

## Tipo 0x52

- V0 (grupo 1079): s11,12 feint_elastico_0_3_f045_in_out (E)
- V1 (grupo 1081): s11,12 feintrun_elastico_3_3_f045_in_out (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x53 (comando 0x1C)

- V0 (grupo 1090): s5,6 feint_inout_0_3_f045
- V1 (grupo 1094): s5,6 feintrun_inout_3_3_f045
- V2: igual que V1
- V3: igual que V0

## Tipo 0x54 (comando 0x1D)

- V0 (grupo 1089): s11,12 feint_inout_0_3_f045 (E)
- V1 (grupo 1093): s11,12 feintrun_inout_3_3_f045 (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x55 (comando 0x1D)

- V0 (grupo 1149): s11,12 feint_outin_0_3_045
- V1 (grupo 1151): s11,12 feintrun_outin_3_3_045
- V2: igual que V1
- V3: igual que V0

## Tipo 0x56 (comando 0x1C)

- V0 (grupo 1148): s5,6 feint_outin_0_3_045 (E)
- V1 (grupo 1150): s5,6 feintrun_outin_3_3_045 (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x57

- V0 (grupo 1076): s5,6 feint_elasticoreturn_0_3_f045_in
- V1 (grupo 1078): s5,6 feintrun_elasticoreturn_3_3_f045_in
- V2: igual que V1
- V3: igual que V0

## Tipo 0x58

- V0 (grupo 1075): s11,12 feint_elasticoreturn_0_3_f045_in (E)
- V1 (grupo 1077): s11,12 feintrun_elasticoreturn_3_3_f045_in (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x59

- V0 (grupo 1215): s5,6 feint_sliderabona_0_3_f045
- V1: sin animaciones
- V2: sin animaciones
- V3: igual que V0

## Tipo 0x5A

- V0 (grupo 1214): s11,12 feint_sliderabona_0_3_f045 (E)
- V1: sin animaciones
- V2: sin animaciones
- V3: igual que V0

## Tipo 0x5B (comando 0x1A)

- V0 (grupo 1084): s0,17 feint_sombreroflick_meialua_0_3_180_y0_instep_ver23; s8,9 feint_heellift_0_3_000
- V1 (grupo 1088): s8,9 feintrun_heellift_3_3_000
- V2: igual que V1
- V3: sin animaciones

## Tipo 0x5C (comando 0x1A)

- V0 (grupo 1083): s0,17 feint_sombreroflick_meialua_0_3_180_y0_instep_ver23 (E); s8,9 feint_heellift_0_3_000 (E)
- V1 (grupo 1087): s8,9 feintrun_heellift_3_3_000 (E)
- V2: igual que V1
- V3: sin animaciones

## Tipo 0x5D

- V0: sin animaciones
- V1 (grupo 1118): s12,13,14 feintrun_kick_3_3_090_sole_nutmeg
- V2: igual que V1
- V3: sin animaciones

## Tipo 0x5E

- V0: sin animaciones
- V1 (grupo 1117): s3,4,5 feintrun_kick_3_3_090_sole_nutmeg (E)
- V2: igual que V1
- V3: sin animaciones

## Tipo 0x5F

- V0 (grupo 1221): s3,4 feint_stepkick_0_3_f090; s5,6 feint_stepkick_0_3_f045; s7,8,9,10 feint_stepkick_0_3_000
- V1 (grupo 1223): s3,4 feintrun_stepkick_meialua_2_3_f067_y0_ver12; s5,6 feintrun_stepkick_3_4_f045_y0_ver23; s7,8,9,10 feintrun_stepkick_3_4_f000_y0_ver23
- V2: igual que V1
- V3: igual que V0

## Tipo 0x60

- V0 (grupo 1220): s7,8,9,10 feint_stepkick_0_3_000 (E); s11,12 feint_stepkick_0_3_f045 (E); s13,14 feint_stepkick_0_3_f090 (E)
- V1 (grupo 1222): s7,8,9,10 feintrun_stepkick_3_4_f000_y0_ver23 (E); s11,12 feintrun_stepkick_3_4_f045_y0_ver23 (E); s13,14 feintrun_stepkick_meialua_2_3_f067_y0_ver12 (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x61 (comando 0x18)

- V0 (grupo 1068): s3,4 feint_drawopen_0_3_f090; s5,6 feint_drawopen_0_3_f045; s7,8,9,10 feint_drawopen_0_3_000; s11,12 feint_drawclose_0_3_045_y0_sole_in_ver21; s13,14 feint_L_0_3_090
- V1 (grupo 1070): s3,4 feintrun_drawopen_3_3_f090; s5,6 feintrun_drawopen_3_3_f045; s7,8,9,10 feintrun_drawopen_3_3_000; s11,12 feintrun_drawclose_3_3_045_y0_sole_in_ver20; s13,14 feintrun_L_3_3_090
- V2: igual que V1
- V3: igual que V0

## Tipo 0x62 (comando 0x18)

- V0 (grupo 1067): s3,4 feint_L_0_3_090 (E); s5,6 feint_drawclose_0_3_045_y0_sole_in_ver21 (E); s7,8,9,10 feint_drawopen_0_3_000 (E); s11,12 feint_drawopen_0_3_f045 (E); s13,14 feint_drawopen_0_3_f090 (E)
- V1 (grupo 1069): s3,4 feintrun_L_3_3_090 (E); s5,6 feintrun_drawclose_3_3_045_y0_sole_in_ver20 (E); s7,8,9,10 feintrun_drawopen_3_3_000 (E); s11,12 feintrun_drawopen_3_3_f045 (E); s13,14 feintrun_drawopen_3_3_f090 (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x63

- V0 (grupo 1133): s13,14 feint_L_0_3_090
- V1 (grupo 1135): s13,14 feintrun_L_3_3_090
- V2: igual que V1
- V3: igual que V0

## Tipo 0x64

- V0 (grupo 1132): s3,4 feint_L_0_3_090 (E)
- V1 (grupo 1134): s3,4 feintrun_L_3_3_090 (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x65

- V0 (grupo 1139): s5,6 feint_nutmeg_0_4_f045_out; s7 feint_nutmeg_0_4_f022_in; s8,9 feint_nutmeg_0_4_000; s10 feint_nutmeg_0_4_022_in; s11,12 feint_nutmeg_0_4_045_in
- V1 (grupo 1143): s0,1,2,3 feintrun_nutmeg_3_4_f135_sole; s5,6 feintrun_nutmeg_3_4_f045_out; s7 feintrun_nutmeg_3_4_f022_out; s8,9 feintrun_nutmeg_3_4_000; s10 feintrun_nutmeg_3_4_022_in; s11,12 feintrun_nutmeg_3_4_045_in
- V2: igual que V1
- V3: igual que V0

## Tipo 0x66

- V0 (grupo 1138): s5,6 feint_nutmeg_0_4_045_in (E); s7 feint_nutmeg_0_4_022_in (E); s8,9 feint_nutmeg_0_4_000 (E); s10 feint_nutmeg_0_4_f022_in (E); s11,12 feint_nutmeg_0_4_f045_out (E)
- V1 (grupo 1142): s5,6 feintrun_nutmeg_3_4_045_in (E); s7 feintrun_nutmeg_3_4_022_in (E); s8,9 feintrun_nutmeg_3_4_000 (E); s10 feintrun_nutmeg_3_4_f022_out (E); s11,12 feintrun_nutmeg_3_4_f045_out (E); s14,15,16,17 feintrun_nutmeg_3_4_f135_sole (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x67

- V0: sin animaciones
- V1 (grupo 1124): s8,9 feintrun_kick_3_3_000_stepkick_ver2
- V2: sin animaciones
- V3: sin animaciones

## Tipo 0x68

- V0: sin animaciones
- V1 (grupo 1123): s8,9 feintrun_kick_3_3_000_stepkick_ver2 (E)
- V2: sin animaciones
- V3: sin animaciones

## Tipo 0x69

- V0 (grupo 1137): s8,9 feint_L_0_3_000_doubletouch
- V1: sin animaciones
- V2: sin animaciones
- V3: sin animaciones

## Tipo 0x6A

- V0 (grupo 1136): s8,9 feint_L_0_3_000_doubletouch (E)
- V1: sin animaciones
- V2: sin animaciones
- V3: sin animaciones

## Tipo 0x6B

- V0 (grupo 1098): s8,9,10 feint_kick_0_0_000_notouch_ver11; s11,12 feint_kick_0_0_045_notouch_kicktheground_ver11
- V1: sin animaciones
- V2: sin animaciones
- V3: sin animaciones

## Tipo 0x6C

- V0 (grupo 1097): s5,6 feint_kick_0_0_045_notouch_kicktheground_ver11 (E); s7,8,9 feint_kick_0_0_000_notouch_ver11 (E)
- V1: sin animaciones
- V2: sin animaciones
- V3: sin animaciones

## Tipo 0x6D

- V0 (grupo 1100): s8,9,10 sin nombre (#1904); s11,12 feint_kick_0_0_045_notouch_kicktheground_ver11
- V1: sin animaciones
- V2: sin animaciones
- V3: sin animaciones

## Tipo 0x6E

- V0 (grupo 1099): s5,6 feint_kick_0_0_045_notouch_kicktheground_ver11 (E); s7,8,9 sin nombre (#1904) (E)
- V1: sin animaciones
- V2: sin animaciones
- V3: sin animaciones

## Tipo 0x6F

- V0: sin animaciones
- V1 (grupo 1120): s4,5 feintrun_kick_3_0_090_rabona_ver2
- V2: igual que V1
- V3: sin animaciones

## Tipo 0x70

- V0: sin animaciones
- V1 (grupo 1119): s12,13 feintrun_kick_3_0_090_rabona_ver2 (E)
- V2: igual que V1
- V3: sin animaciones

## Tipo 0x71

- V0: sin animaciones
- V1 (grupo 1122): s8,9 feintrun_kick_3_3_000_rabona_ver2
- V2: igual que V1
- V3: sin animaciones

## Tipo 0x72

- V0: sin animaciones
- V1 (grupo 1121): s8,9 feintrun_kick_3_3_000_rabona_ver2 (E)
- V2: igual que V1
- V3: sin animaciones

## Tipo 0x73

- V0 (grupo 1052): s5,6,7 feint_ballroll_scissors_0_3_f045_y0_Ltouch_in_ver20; s13,14 feint_ballroll_scissors_0_3_090_y0_Ltouch_out_ver03
- V1 (grupo 1054): s5,6,7 feintrun_ballroll_scissors_3_3_f045_y0_Ltouch_in_ver20; s10,11,12 feintrun_ballroll_scissors_3_3_045_y0_Ltouch_out_ver03
- V2: igual que V1
- V3: igual que V0

## Tipo 0x74

- V0 (grupo 1051): s3,4 feint_ballroll_scissors_0_3_090_y0_Ltouch_out_ver03 (E); s10,11,12 feint_ballroll_scissors_0_3_f045_y0_Ltouch_in_ver20 (E)
- V1 (grupo 1053): s5,6,7 feintrun_ballroll_scissors_3_3_045_y0_Ltouch_out_ver03 (E); s10,11,12 feintrun_ballroll_scissors_3_3_f045_y0_Ltouch_in_ver20 (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x75

- V0 (grupo 1056): s10,11,12 feint_ballroll_stepover_0_3_045_y0_Ltouch_out_ver20
- V1 (grupo 1058): s10,11,12 feintrun_ballroll_stepover_3_3_045_y0_Ltouch_out_ver20
- V2: igual que V1
- V3: igual que V0

## Tipo 0x76

- V0 (grupo 1055): s5,6,7 feint_ballroll_stepover_0_3_045_y0_Ltouch_out_ver20 (E)
- V1 (grupo 1057): s5,6,7 feintrun_ballroll_stepover_3_3_045_y0_Ltouch_out_ver20 (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x77

- V0 (grupo 1060): s5,6,7 feint_ballroll_rabona_0_3_f045_y0_out_ver01
- V1 (grupo 1062): s6,7 feintrun_ballroll_rabona_3_3_f022_y0_out_ver03
- V2: igual que V1
- V3: igual que V0

## Tipo 0x78

- V0 (grupo 1059): s10,11,12 feint_ballroll_rabona_0_3_f045_y0_out_ver01 (E)
- V1 (grupo 1061): s10,11 feintrun_ballroll_rabona_3_3_f022_y0_out_ver03 (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x79

- V0 (grupo 1064): s7,8,9,10 feint_scissors_doubletouch_0_3_000_y0_in_ver20
- V1 (grupo 1066): s7,8,9,10 feintrun_scissors_doubletouch_3_3_000_y0_in_ver01
- V2: igual que V1
- V3: igual que V0

## Tipo 0x7A

- V0 (grupo 1063): s7,8,9,10 feint_scissors_doubletouch_0_3_000_y0_in_ver20 (E)
- V1 (grupo 1065): s7,8,9,10 feintrun_scissors_doubletouch_3_3_000_y0_in_ver01 (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x7B

- V0 (grupo 1153): s2,3,4 feint_roulette_0_3_f090; s5,6 feint_roulette_0_3_f045; s7,8,9,10 feint_roulette_0_3_000
- V1 (grupo 1167): s5,6,7 feintrun_roulettetriple_3_3_f045_y0_axisback_in_ver03
- V2: igual que V1
- V3: igual que V0

## Tipo 0x7C

- V0 (grupo 1152): s7,8,9,10 feint_roulette_0_3_000 (E); s11,12 feint_roulette_0_3_f045 (E); s13,14,15 feint_roulette_0_3_f090 (E)
- V1 (grupo 1166): s10,11,12 feintrun_roulettetriple_3_3_f045_y0_axisback_in_ver03 (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x7D

- V0 (grupo 1169): s1,2,3 feintrun_roulettetriple_meialua_3_3_f135_y0_out_Ltouch_ver01; s4,5,6 feintrun_roulettetriple_3_3_f067_y0_out_Ltouch_ver01
- V1: igual que V0
- V2: igual que V0
- V3 (grupo 1153): s2,3,4 feint_roulette_0_3_f090; s5,6 feint_roulette_0_3_f045; s7,8,9,10 feint_roulette_0_3_000

## Tipo 0x7E

- V0 (grupo 1168): s11,12,13 feintrun_roulettetriple_3_3_f067_y0_out_Ltouch_ver01 (E); s14,15,16 feintrun_roulettetriple_meialua_3_3_f135_y0_out_Ltouch_ver01 (E)
- V1: igual que V0
- V2: igual que V0
- V3 (grupo 1152): s7,8,9,10 feint_roulette_0_3_000 (E); s11,12 feint_roulette_0_3_f045 (E); s13,14,15 feint_roulette_0_3_f090 (E)

## Tipo 0x7F

- V0 (grupo 1086): s0,17 feint_sombreroflick_meialua_0_3_180_y0_instep_ver23; s8,9 feint_rainbowflick_0_3_000_y0_ver20
- V1 (grupo 1088): s8,9 feintrun_heellift_3_3_000
- V2: igual que V1
- V3: sin animaciones

## Tipo 0x80

- V0 (grupo 1085): s0,17 feint_sombreroflick_meialua_0_3_180_y0_instep_ver23 (E); s8,9 feint_rainbowflick_0_3_000_y0_ver20 (E)
- V1 (grupo 1087): s8,9 feintrun_heellift_3_3_000 (E)
- V2: igual que V1
- V3: sin animaciones

## Tipo 0x81

- V0 (grupo 1044): s0,17 feint_doubletouch_0_3_f180; s1,2 feint_doubletouch_0_3_f135; s3,4 feint_doubletouch_0_3_f090; s5,6 feint_doubletouch_0_3_f045; s7,8,9,10 feint_doubletouch_0_3_000_y0_in_in_ver21; s11,12 feint_doubletouch_0_3_045_y0_ver03; s13,14 feint_doubletouch_0_3_090; s15,16 feint_doubletouch_0_3_135
- V1 (grupo 1046): s0,17 feintrun_doubletouch_3_3_f180; s1,2,3 feintrun_doubletouch_3_3_f135; s4 feintrun_doubletouch_3_3_f090; s5,6 feintrun_doubletouch_3_3_f045; s7,8,9,10 feintrun_doubletouch_3_3_000_y0_in_in_ver21; s11,12 feintrun_doubletouch_3_3_045; s13 feintrun_doubletouch_3_3_090; s14,15,16 feintrun_doubletouch_3_3_135
- V2: igual que V1
- V3: igual que V0

## Tipo 0x82

- V0 (grupo 1043): s0,17 feint_doubletouch_0_3_f180 (E); s1,2 feint_doubletouch_0_3_135 (E); s3,4 feint_doubletouch_0_3_090 (E); s5,6 feint_doubletouch_0_3_045_y0_ver03 (E); s7,8,9,10 feint_doubletouch_0_3_000_y0_in_in_ver21 (E); s11,12 feint_doubletouch_0_3_f045 (E); s13,14 feint_doubletouch_0_3_f090 (E); s15,16 feint_doubletouch_0_3_f135 (E)
- V1 (grupo 1045): s0,17 feintrun_doubletouch_3_3_f180 (E); s1,2,3 feintrun_doubletouch_3_3_135 (E); s4 feintrun_doubletouch_3_3_090 (E); s5,6 feintrun_doubletouch_3_3_045 (E); s7,8,9,10 feintrun_doubletouch_3_3_000_y0_in_in_ver21 (E); s11,12 feintrun_doubletouch_3_3_f045 (E); s13 feintrun_doubletouch_3_3_f090 (E); s14,15,16 feintrun_doubletouch_3_3_f135 (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x83

- V0 (grupo 1048): s0,17 feint_doubletouch_0_3_f180; s1,2 feint_doubletouch_0_3_f135; s3,4 feint_doubletouch_0_3_f090_sole_axisback; s5,6 feint_doubletouch_0_3_f045_sole; s7,8,9,10 feint_doubletouch_0_3_000_sole; s11,12 feint_drawdoubletouch_0_3_045_y0_sole_in_ver21; s13,14 feint_doubletouch_0_3_090; s15,16 feint_doubletouch_0_3_135
- V1 (grupo 1050): s0,17 feintrun_doubletouch_3_3_f180; s1,2,3 feintrun_doubletouch_3_3_f135; s4 feintrun_ballroll_onetime_3_3_f045_y0_Ltouch_in_ver03 / feintrun_ballroll_onetime_3_3_f090_y0_Ltouch_in_ver03; s5,6 feintrun_doubletouch_3_3_f045_sole; s7,8,9,10 feintrun_doubletouch_3_3_000_sole; s11,12 feintrun_drawdoubletouch_3_3_045_y0_sole_in_ver21; s13 feintrun_doubletouch_3_3_090; s14,15,16 feintrun_doubletouch_3_3_135
- V2: igual que V1
- V3: igual que V0

## Tipo 0x84

- V0 (grupo 1047): s0,17 feint_doubletouch_0_3_f180 (E); s1,2 feint_doubletouch_0_3_135 (E); s3,4 feint_doubletouch_0_3_090 (E); s5,6 feint_drawdoubletouch_0_3_045_y0_sole_in_ver21 (E); s7,8,9,10 feint_doubletouch_0_3_000_sole (E); s11,12 feint_doubletouch_0_3_f045_sole (E); s13,14 feint_doubletouch_0_3_f090_sole_axisback (E); s15,16 feint_doubletouch_0_3_f135 (E)
- V1 (grupo 1049): s0,17 feintrun_doubletouch_3_3_f180 (E); s1,2,3 feintrun_doubletouch_3_3_135 (E); s4 feintrun_doubletouch_3_3_090 (E); s5,6 feintrun_drawdoubletouch_3_3_045_y0_sole_in_ver21 (E); s7,8,9,10 feintrun_doubletouch_3_3_000_sole (E); s11,12 feintrun_doubletouch_3_3_f045_sole (E); s13 feintrun_ballroll_onetime_3_3_f045_y0_Ltouch_in_ver03 / feintrun_ballroll_onetime_3_3_f090_y0_Ltouch_in_ver03 (E); s14,15,16 feintrun_doubletouch_3_3_f135 (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x85 (comando 0x24)

- V0 (grupo 1225): s3,4 feint_doubletouch_0_3_090 (E); s5,6,7 feint_doubletouch_0_3_000 (E)
- V1 (grupo 1235): s3,4 feintrun_doubletouch_3_3_090 (E); s5,6,7,10,11,12 feintrun_doubletouch_3_3_000_sole (E); s13,14 feintrun_doubletouch_3_3_f090 (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x86 (comando 0x24)

- V0 (grupo 1224): s10,11,12 feint_doubletouch_0_3_000; s13,14 feint_doubletouch_0_3_090
- V1 (grupo 1234): s3,4 feintrun_doubletouch_3_3_f090; s5,6,7,10,11,12 feintrun_doubletouch_3_3_000_sole; s13,14 feintrun_doubletouch_3_3_090
- V2: igual que V1
- V3: igual que V0

## Tipo 0x87

- V0 (grupo 1227): s3,4 dribble_0_3_slide_f090_out_ver7; s5,6,7 dribble_0_3_slide_f045_out_ver7
- V1 (grupo 1235): s3,4 feintrun_doubletouch_3_3_090 (E); s5,6,7,10,11,12 feintrun_doubletouch_3_3_000_sole (E); s13,14 feintrun_doubletouch_3_3_f090 (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x88

- V0 (grupo 1226): s10,11,12 dribble_0_3_slide_f045_out_ver7 (E); s13,14 dribble_0_3_slide_f090_out_ver7 (E)
- V1 (grupo 1234): s3,4 feintrun_doubletouch_3_3_f090; s5,6,7,10,11,12 feintrun_doubletouch_3_3_000_sole; s13,14 feintrun_doubletouch_3_3_090
- V2: igual que V1
- V3: igual que V0

## Tipo 0x89 (comando 0x25)

- V0 (grupo 1229): s0,17 feint_doubletouch_0_3_f180 (E); s1,2 feint_doubletouch_0_3_135 (E); s3,4 feint_doubletouch_0_3_090 (E); s5,6 feint_drawdoubletouch_0_3_045_y0_sole_in_ver21 (E); s7,8,9,10 feint_doubletouch_0_3_000 (E); s11,12 feint_doubletouch_0_3_f045_sole (E); s13,14 feint_doubletouch_0_3_f090_sole_axisback (E); s15,16 feint_doubletouch_0_3_f135 (E)
- V1 (grupo 1237): s0,1,16,17 feintrun_doubletouch_3_3_f180 (E); s2 feintrun_doubletouch_3_3_135 (E); s3,4 feintrun_doubletouch_3_3_090 (E); s5,6 feintrun_doubletouch_3_3_045 (E); s7,8,9,10 feintrun_doubletouch_3_3_000_sole (E); s11,12 feintrun_doubletouch_3_3_f045 (E); s13,14 feintrun_doubletouch_3_3_f090 (E); s15 feintrun_doubletouch_3_3_f135 (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x8A (comando 0x25)

- V0 (grupo 1228): s0,17 feint_doubletouch_0_3_f180; s1,2 feint_doubletouch_0_3_f135; s3,4 feint_doubletouch_0_3_f090_sole_axisback; s5,6 feint_doubletouch_0_3_f045_sole; s7,8,9,10 feint_doubletouch_0_3_000; s11,12 feint_drawdoubletouch_0_3_045_y0_sole_in_ver21; s13,14 feint_doubletouch_0_3_090; s15,16 feint_doubletouch_0_3_135
- V1 (grupo 1236): s0,1,16,17 feintrun_doubletouch_3_3_f180; s2 feintrun_doubletouch_3_3_f135; s3,4 feintrun_doubletouch_3_3_f090; s5,6 feintrun_doubletouch_3_3_f045; s7,8,9,10 feintrun_doubletouch_3_3_000_sole; s11,12 feintrun_doubletouch_3_3_045; s13,14 feintrun_doubletouch_3_3_090; s15 feintrun_doubletouch_3_3_135
- V2: igual que V1
- V3: igual que V0

## Tipo 0x8B (comando 0x26)

- V0 (grupo 1231): s0,17 dribble_0_3_slide_180_sole_v3
- V1 (grupo 1239): s0,17 dribblerun_3_3_slide_180_sole
- V2: igual que V1
- V3: igual que V0

## Tipo 0x8C (comando 0x26)

- V0 (grupo 1230): s0,17 dribble_0_3_slide_180_sole_v3 (E)
- V1 (grupo 1238): s0,17 dribblerun_3_3_slide_180_sole (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x8D (comando 0x27)

- V0 (grupo 1233): s0,17 dribble_0_3_f180_sole; s1,2 dribble_0_3_f135_sole; s3,4 feint_drawopen_0_3_f090; s5,6 feint_drawopen_0_3_f045; s7,8,9,10 feint_drawopen_0_3_000; s11,12 feint_drawclose_0_3_045_y0_sole_in_ver21; s13,14 feint_L_0_3_090; s15,16 dribble_0_3_135_sole
- V1 (grupo 1241): s3,4 feintrun_drawopen_3_3_f090; s5,6 feintrun_drawopen_3_3_f045; s7,8,9,10 feintrun_drawopen_3_3_000; s11,12 feintrun_drawclose_3_3_045_y0_sole_in_ver20; s13,14 feintrun_L_3_3_090
- V2: igual que V1
- V3: igual que V0

## Tipo 0x8E (comando 0x27)

- V0 (grupo 1232): s0,17 dribble_0_3_f180_sole (E); s1,2 dribble_0_3_135_sole (E); s3,4 feint_L_0_3_090 (E); s5,6 feint_drawclose_0_3_045_y0_sole_in_ver21 (E); s7,8,9,10 feint_drawopen_0_3_000 (E); s11,12 feint_drawopen_0_3_f045 (E); s13,14 feint_drawopen_0_3_f090 (E); s15,16 dribble_0_3_f135_sole (E)
- V1 (grupo 1240): s3,4 feintrun_L_3_3_090 (E); s5,6 feintrun_drawclose_3_3_045_y0_sole_in_ver20 (E); s7,8,9,10 feintrun_drawopen_3_3_000 (E); s11,12 feintrun_drawopen_3_3_f045 (E); s13,14 feintrun_drawopen_3_3_f090 (E)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x8F (comando 0x28)

- V0 (grupo 1243): s0,1,16,17 dribbleslide090_3_3_180_sole; s2,3,4 dribbleslide090_3_3_f090_y0_out_ver21; s5,6,7 sin nombre (#782); s10,11 feintrun_doubletouch_3_3_000_sole (E); s12,13,14,15 dribbleslide090_3_3_slide_090_in_ver7
- V1: igual que V0
- V2: igual que V0
- V3: igual que V0

## Tipo 0x90 (comando 0x28)

- V0 (grupo 1242): s0,1,16,17 dribbleslide090_3_3_180_sole; s2,3,4 dribbleslide090_3_3_f090_y0_out_ver21; s5,6,7 sin nombre (#782); s10,11,12 feintrun_doubletouch_3_3_000_sole; s13,14,15 dribbleslide090_3_3_slide_090_in_ver7
- V1: igual que V0
- V2: igual que V0
- V3: igual que V0

## Tipo 0x91

- V0 (grupo 1245): s8,9 sin nombre (#3651)
- V1 (grupo 1038): s0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17 feintrun_bodyfake_3_3_000
- V2: igual que V1
- V3 (grupo 1213): s1,2,3,4 feintslide090_bodyfake_3_3_slide_090_L (E); s5,6 feintslide045_bodyfake_3_3_slide_045_L (E); s11,12 feintslide045_bodyfake_3_3_slide_045_R; s13,14,15,16 feintslide090_bodyfake_3_3_slide_090_R

## Tipo 0x92

- V0 (grupo 1244): s8,9 sin nombre (#3651) (E)
- V1 (grupo 1038): s0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17 feintrun_bodyfake_3_3_000
- V2: igual que V1
- V3 (grupo 1213): s1,2,3,4 feintslide090_bodyfake_3_3_slide_090_L (E); s5,6 feintslide045_bodyfake_3_3_slide_045_L (E); s11,12 feintslide045_bodyfake_3_3_slide_045_R; s13,14,15,16 feintslide090_bodyfake_3_3_slide_090_R

## Tipo 0x93

- V0 (grupo 1092): s5,6 feint_outout_0_3_f045_y0_ver23
- V1: igual que V0
- V2: igual que V0
- V3: igual que V0

## Tipo 0x94

- V0 (grupo 1091): s11,12 feint_outout_0_3_f045_y0_ver23 (E)
- V1: igual que V0
- V2: igual que V0
- V3: igual que V0

## Tipo 0x95

- V0 (grupo 1153): s2,3,4 feint_roulette_0_3_f090; s5,6 feint_roulette_0_3_f045; s7,8,9,10 feint_roulette_0_3_000
- V1 (grupo 1157): s11,12,13 sin nombre (#4294)
- V2: igual que V1
- V3: igual que V0

## Tipo 0x96

- V0 (grupo 1152): s7,8,9,10 feint_roulette_0_3_000 (E); s11,12 feint_roulette_0_3_f045 (E); s13,14,15 feint_roulette_0_3_f090 (E)
- V1 (grupo 1156): s4,5,6 sin nombre (#4294) (E)
- V2: igual que V1
- V3: igual que V0
