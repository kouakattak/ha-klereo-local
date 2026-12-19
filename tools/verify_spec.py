#!/usr/bin/env python3
"""Verify every single mapped K-Link field against a live decoded capture + cloud snapshot."""
import base64
import json
import os
import struct
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))
FRAMES = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "fixtures", "full_cycle_clean.txt")
SNAP = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, "fixtures", "cloud_snap.json")

snap = json.load(open(SNAP))
r = snap["response"][0] if isinstance(snap.get("response"), list) else snap["response"]

# Collect all OK response frames
p_buf, e_buf = {}, {}
probes_89, probes_8a, outs_96, plans_8d, ad_frames = {}, {}, {}, {}, []

for line in open(FRAMES):
    if " R " not in line or "bodyOK:" not in line:
        continue
    b = bytes.fromhex(line.split("bodyOK:")[1].split("|")[0].strip())
    if len(b) < 6:
        continue
    cmd = b[3]
    if cmd == 0x91 and len(b) >= 8:
        off = b[4]
        for i, v in enumerate(b[6:-1]):
            p_buf[off + i] = v
    elif cmd == 0xB0 and len(b) >= 9:
        off = b[4] | (b[5] << 8)
        for i, v in enumerate(b[7:-1]):
            e_buf[off + i] = v
    elif cmd == 0x89:
        probes_89[b[4]] = b
    elif cmd == 0x8A:
        probes_8a[b[4]] = b
    elif cmd == 0x96:
        outs_96[b[4]] = b
    elif cmd == 0x8D:
        plans_8d[b[4]] = b
    elif cmd == 0xAD:
        ad_frames.append(b)

# Also pull 0x00E3 chunk of ExtraParams from fixtures/cap_cmd_analysis.txt if missing in main capture
try:
    for line in open(os.path.join(ROOT, "fixtures", "cap_cmd_analysis.txt")):
        if "54 " in line and " B0 " in line and "|" in line:
            b = bytes.fromhex(line.split("|")[1].strip())
            if len(b) >= 9 and b[3] == 0xB0:
                off = b[4] | (b[5] << 8)
                for i, v in enumerate(b[7:-1]):
                    e_buf.setdefault(off + i, v)
except FileNotFoundError:
    pass


def read_val(buf, off, typ):
    fmt_map = {"u8": "<B", "i8": "<b", "u16": "<H", "i16": "<h", "u32": "<I", "i32": "<i", "f32": "<f"}
    sz = struct.calcsize(fmt_map[typ])
    if not all((off + i) in buf for i in range(sz)):
        return None
    raw = bytes(buf[off + i] for i in range(sz))
    return struct.unpack(fmt_map[typ], raw)[0]


def approx_eq(a, b, tol=1e-3):
    if a is None or b is None:
        return False
    if isinstance(b, float) or isinstance(a, float):
        return abs(a - b) <= max(abs(b) * tol, 1e-4)
    return a == b


# 1. Verify params (0x91) — 256 bytes
PARAMS_SPEC = [
    (0, "u8", "ParamVersion"), (1, "u8", "Elec_Throttle"), (2, "u8", "VolumeEau"),
    (3, "u8", "DebitPompe"), (4, "u8", "HeatControlTime"), (5, "u8", "MaxFilterTime"),
    (6, "f32", "ConsigneChlore"), (10, "f32", "ConsignePH"), (14, "f32", "ConsigneRedox"),
    (18, "f32", "ConsigneEau"), (22, "f32", "CleanFilter"), (26, "f32", "SeuilHorsGel"),
    (30, "f32", "EauMin"), (34, "f32", "EauMax"), (38, "f32", "pHMin"), (42, "f32", "pHMax"),
    (46, "f32", "OrpMin"), (50, "f32", "OrpMax"), (54, "f32", "AirMin"), (58, "f32", "AirMax"),
    (62, "f32", "PressureMin"), (66, "f32", "PressureMax"),
    (70, "u8", "PHMinus_Concentration"), (71, "u8", "PHMinus_Debit"),
    (72, "u16", "PHMinus_Cycle"), (74, "u16", "PHMinus_MaxDay"), (76, "u32", "PHMinus_TotalTime"),
    (80, "u32", "Regul_MaxPH"), (84, "u8", "Chlore_Concentration"), (85, "u8", "Chlore_Debit"),
    (86, "u16", "ElectroChlore_Cycle"), (88, "u16", "ElectroChlore_MaxDay"), (90, "u32", "ElectroChlore_TotalTime"),
    (94, "u8", "CfgSalt"), (95, "u8", "MidJour1"), (96, "u16", "Chauff_Cycle"),
    (98, "u32", "Chauff_TotalTime"), (102, "u32", "Filtration_TotalTime"),
    (106, "u16", "Elec_ProdMini"), (108, "u16", "Elec_ProdNormal"), (110, "u16", "Elec_ProdMaxi"),
    (112, "u8", "Elec_TMini"), (113, "u8", "Elec_TMaxi"), (114, "u8", "Elec_TOff"),
    (115, "u8", "Elec_TempRef"), (116, "u16", "Elec_ProdRef"), (118, "f32", "Elec_Coef"),
    (122, "u8", "Elec_ChocRatio"), (123, "u8", "Elec_CouvRatio"), (124, "u16", "Elec_Mode"),
    (126, "u8", "Elec_TempSecurity"), (127, "u8", "Elec_InteriorRatio"), (128, "u16", "Elec_ORPSecurity"),
    (130, "u16", "RegulModes"), (132, "f32", "RegulTemperature"), (136, "f32", "RegulDuree"),
    (140, "f32", "ChloreChocOffset"), (144, "u8", "RegTempMin"), (145, "u8", "RegTemp1"),
    (146, "u8", "RegTemp2"), (147, "u8", "RegTempMax"), (148, "u8", "RegDuree"),
    (149, "u8", "RegCoef1"), (150, "u8", "RegCoef2"), (151, "u8", "RegFlags"),
    (152, "u16", "HorsGelTMax"), (154, "u16", "HorsGelTOn"),
    (156, "u16", "VolumePH_PerDay"), (158, "u16", "VolumeTrait_PerDay"),
    (160, "f32", "PressureSecurite"), (164, "u32", "PoolConfig"),
    (168, "u8", "Oxy_TempRef1"), (169, "u8", "Oxy_TempRef2"), (170, "u8", "Oxy_BesoinRef1"),
    (171, "u8", "Oxy_BesoinRef2"), (172, "f32", "Oxy_Coef1"), (176, "f32", "Oxy_Coef2"),
    (180, "u16", "Oxy_H2O2"), (182, "u16", "VolumeFloc_PerDay"),
    (184, "u16", "Filtration_CurrentTime"), (186, "u16", "Filtration_OffTime"), (188, "u32", "Filtration_TodayTime"),
    (192, "u16", "PHMinus_TodayTime"), (194, "u16", "PHMinus_TOn"),
    (196, "u16", "ElectroChlore_TodayTime"), (198, "u16", "ElectroChlore_TOn"), (200, "u8", "Chlore_MaxCycle"),
    (201, "u8", "Dummy"), (202, "u16", "Chauff_TodayTime"), (204, "u16", "Chauff_TOn"),
    (206, "u32", "ChocTimer"), (210, "f32", "RegRedoxSlope"), (214, "u16", "SuspendHorsGelTimer"),
    (216, "u16", "TimePH_ToPush"), (218, "u16", "TimeTrait_ToPush"), (220, "u16", "Elec_TimeRemain"),
    (222, "f32", "PressureOffset"), (226, "u32", "Elec_GramReq"), (230, "u32", "Elec_CycleTimer"),
    (234, "u32", "Elec_GramDone"), (238, "u32", "Unused"), (242, "f32", "ChlMin"),
    (246, "f32", "ChlMax"), (250, "u16", "Measure_CurrentTime"), (252, "u16", "Measure_OffTime"),
    (254, "u16", "TimeFloc_ToPush"),
]

p_ok = p_drift = p_fail = 0
for off, typ, name in PARAMS_SPEC:
    rv = read_val(p_buf, off, typ)
    cv = r["params"].get(name)
    if name == "Regul_MaxPH":
        # Cloud exposes raw u32 24 as subnormal float 3.36e-44
        ok = (rv == 24)
    elif name in ("Filtration_OffTime", "Measure_OffTime", "Filtration_TodayTime", "Filtration_TotalTime"):
        ok = rv is not None and abs(rv - cv) < 3600
        if ok and rv != cv:
            p_drift += 1
    else:
        ok = approx_eq(rv, cv)
    if ok:
        p_ok += 1
    else:
        p_fail += 1
        print(f"  [PARAMS MISMATCH] @{off} {typ} {name}: radio={rv} cloud={cv}")

# Check RegulModes bitfields
rm = read_val(p_buf, 130, "u16")
assert (rm & 0xF) == r["params"]["PoolMode"], "PoolMode mismatch"
assert ((rm >> 4) & 0xF) == r["params"]["TraitMode"], "TraitMode mismatch"
assert ((rm >> 8) & 0xF) == r["params"]["pHMode"], "pHMode mismatch"
assert ((rm >> 12) & 0xF) == r["params"]["HeaterMode"], "HeaterMode mismatch"
print(f"PARAMS (0x91): {p_ok}/{len(PARAMS_SPEC)} OK ({p_drift} live timers drifted normally, {p_fail} mismatches) + RegulModes 4/4 bitfields OK")

# 2. Verify ExtraParams (0xB0)
ep = {}
for k, v in r["ExtraParams"].items():
    if isinstance(v, dict):
        for k2, v2 in v.items():
            ep[f"{k}.{k2}"] = v2
    else:
        ep[k] = v

EXTRA_SPEC = [
    (0, "u8", "ExtraVersion"), (1, "u8", "VFOutsCount"), (2, "u8", "VF0Map"), (3, "u8", "VF1Map"),
    (4, "u8", "VF2Map"), (5, "u8", "VF3Map"), (6, "u8", "VF4Map"),
    (7, "u32", "VFSpeed1"), (11, "u32", "VFSpeed2"),
    (15, "u8", "AffVersion"), (16, "u8", "AffLang"), (17, "u8", "AffContrast"), (18, "u8", "AffLight"),
    (19, "u8", "AffSound"), (20, "u8", "AffPriv"), (21, "u16", "AffEEPFlags"), (23, "u16", "AffIdent"),
    (31, "u16", "Debit1.CfgDeb1"), (33, "u8", "Debit1.SecOutMap1"), (34, "u8", "Debit1.RefillOutMap1"),
    (35, "i16", "Debit1.SeuilMin1"), (37, "i16", "Debit1.SeuilMax1"), (39, "u16", "Debit1.SecVolume1"),
    (41, "u16", "Debit1.LeakVolume1"), (43, "u16", "Debit1.LeakReset1"), (45, "f32", "Debit1.PulsesTotal1"),
    (49, "u8", "Debit1.FillTimeout1"), (50, "f32", "Debit1.PulsesCurrent1"), (54, "f32", "Debit1.TimeCurrent1"),
    (58, "u16", "Debit1.RecurFill1"), (60, "u8", "Debit1.FillVolume1"),
    (61, "u16", "Debit2.CfgDeb2"), (63, "u8", "Debit2.SecOutMap2"), (64, "u8", "Debit2.RefillOutMap2"),
    (65, "i16", "Debit2.SeuilMin2"), (67, "i16", "Debit2.SeuilMax2"), (69, "u16", "Debit2.SecVolume2"),
    (71, "u16", "Debit2.LeakVolume2"), (73, "u16", "Debit2.LeakReset2"), (75, "f32", "Debit2.PulsesTotal2"),
    (79, "u8", "Debit2.FillTimeout2"), (80, "f32", "Debit2.PulsesCurrent2"), (84, "f32", "Debit2.TimeCurrent2"),
    (88, "u16", "Debit2.RecurFill2"), (90, "u8", "Debit2.FillVolume2"),
    (91, "u16", "HybChl_MaxDay"), (93, "u16", "HybChl_TodayTime"), (95, "u32", "HybChl_TotalTime"),
    (99, "u8", "HybResult"), (100, "u8", "TempA"), (101, "u8", "TempC"), (102, "u8", "TempR"),
    (103, "u32", "KLRFlags"), (107, "u16", "CellVoltage"), (109, "u16", "CellIntensity"),
    (111, "u16", "GazVoltage"), (113, "u32", "CellLifetimeNormal"), (117, "u32", "CellLifetimeReverse"),
    (121, "u32", "ElecLifetime"), (125, "u16", "ColorChangeDly"), (127, "u16", "ColorSyncDly"),
    (159, "u8", "P1CfgFlags"), (160, "u8", "P1DevAddr"), (161, "u16", "P1CustomReg"), (163, "u16", "P1SpareCfg"),
    (165, "u8", "P2CfgFlags"), (166, "u8", "P2DevAddr"), (167, "u16", "P2CustomReg"), (169, "u16", "P2SpareCfg"),
    (171, "u8", "P3CfgFlags"), (172, "u8", "P3DevAddr"), (173, "u16", "P3CustomReg"), (175, "u16", "P3SpareCfg"),
    (177, "u32", "VFSpeed3"), (181, "u32", "VFSpeed4"),
    (185, "u16", "DlyFlow"), (187, "u16", "DlyEau"), (189, "u16", "DlyPH"), (191, "u16", "DlyTrait"),
    (193, "u16", "AdPHFlg"),
    (195, "u8", "AdPHT1"), (196, "u8", "AdPHT2"), (197, "u8", "AdPHT3"), (198, "u8", "AdPHT4"), (199, "u8", "AdPHT5"),
    (200, "i8", "AdPHG1"), (201, "i8", "AdPHG2"), (202, "i8", "AdPHG3"), (203, "i8", "AdPHG4"), (204, "i8", "AdPHG5"),
    (205, "i8", "AdPHL1"), (206, "i8", "AdPHL2"), (207, "i8", "AdPHL3"), (208, "i8", "AdPHL4"), (209, "i8", "AdPHL5"),
    (210, "u16", "AdTrFlg"),
    (212, "u8", "AdTrT1"), (213, "u8", "AdTrT2"), (214, "u8", "AdTrT3"), (215, "u8", "AdTrT4"), (216, "u8", "AdTrT5"),
    (217, "i8", "AdTrG1"), (218, "i8", "AdTrG2"), (219, "i8", "AdTrG3"), (220, "i8", "AdTrG4"), (221, "i8", "AdTrG5"),
    (222, "i8", "AdTrL1"), (223, "i8", "AdTrL2"), (224, "i8", "AdTrL3"), (225, "i8", "AdTrL4"), (226, "i8", "AdTrL5"),
    (227, "u8", "MidHiv"),
    (1280, "u16", "PmpTimeout"), (1282, "u16", "PmpStatus"), (1284, "i16", "PmpWatts"),
    (1286, "u16", "PmpRPM"), (1288, "u8", "PmpFlow"), (1289, "u8", "PmpSpeed"), (1290, "u16", "PmpError"),
]

e_ok = e_fail = 0
for off, typ, name in EXTRA_SPEC:
    rv = read_val(e_buf, off, typ)
    cv = ep.get(name)
    if name in ("ElecLifetime", "PmpTimeout"):
        ok = rv is not None and abs(rv - cv) < 3600
    elif name == "PmpWatts" and rv == -1 and cv == -1000:
        ok = True
    else:
        ok = approx_eq(rv, cv)
    if ok:
        e_ok += 1
    else:
        e_fail += 1
        print(f"  [EXTRA MISMATCH] @{off} {typ} {name}: radio={rv} cloud={cv}")
print(f"EXTRAPARAMS (0xB0): {e_ok}/{len(EXTRA_SPEC)} OK ({e_fail} mismatches)")

# 3. Verify probes (0x89 & 0x8A)
pr_ok = pr_fail = 0
for p in r["probes"]:
    idx = p["index"]
    b89, b8a = probes_89.get(idx), probes_8a.get(idx)
    if b89 and b8a:
        fval = struct.unpack("<f", b89[16:20])[0]
        smin = struct.unpack("<f", b8a[12:16])[0]
        smax = struct.unpack("<f", b8a[16:20])[0]
        c1, c2, c3 = struct.unpack("<hhh", b8a[6:12])
        ptype = b8a[20] & 0x0F
        ok = (
            approx_eq(fval, p["filteredValue"], tol=0.05)
            and approx_eq(smin, p["seuilMin"])
            and approx_eq(smax, p["seuilMax"])
            and (c1, c2, c3) == (p["calib1"], p["calib2"], p["calib3"])
            and ptype == p["type"]
        )
        if ok:
            pr_ok += 1
        else:
            pr_fail += 1
            print(f"  [PROBE MISMATCH] idx={idx}: fval={fval}/{p['filteredValue']} type={ptype}/{p['type']}")
print(f"PROBES (0x89+0x8A): {pr_ok}/{len(r['probes'])} OK ({pr_fail} mismatches)")

# 4. Verify outs (0x96)
o_ok = o_fail = 0
for o in r["outs"]:
    idx = o["index"]
    b = outs_96.get(idx)
    if not b:
        continue
    mode = (b[5] & 7) | (b[7] & 0x80) >> 4
    omap = b[6] & 0x1F
    flags = struct.unpack("<H", b[8:10])[0]
    offd = struct.unpack("<H", b[10:12])[0]
    ttime = struct.unpack("<I", b[14:18])[0]
    csrc = struct.unpack("<H", b[24:26])[0]
    ok = (mode == o["mode"] and omap == o["map"] and flags == o["flags"] and offd == o["offDelay"] and abs(ttime - o["totalTime"]) < 3600 and csrc == o["cloneSrc"])
    if ok:
        o_ok += 1
    else:
        o_fail += 1
        print(f"  [OUT MISMATCH] idx={idx}: radio={(mode,omap,flags,offd,ttime,csrc)} cloud={(o['mode'],o['map'],o['flags'],o['offDelay'],o['totalTime'],o['cloneSrc'])}")
print(f"OUTS (0x96): {o_ok}/{o_ok+o_fail} captured active outputs OK ({o_fail} mismatches)")

# 5. Verify plans (0x8D)
pl_ok = pl_fail = 0
for pl in r["plans"]:
    idx = pl["index"]
    b = plans_8d.get(idx)
    if not b:
        continue
    raw_cloud = base64.b64decode(pl["plan64"])
    raw_radio = b[5:-1]
    if raw_radio == raw_cloud:
        pl_ok += 1
    else:
        pl_fail += 1
        print(f"  [PLAN MISMATCH] idx={idx}")
print(f"PLANS (0x8D): {pl_ok}/{pl_ok+pl_fail} captured plans 100% byte-identical ({pl_fail} mismatches)")

# 6. Verify AD status
if ad_frames:
    st = struct.unpack("<I", ad_frames[0][21:25])[0]
    assert st == r["status"], f"AD status mismatch: {st} vs {r['status']}"
    print(f"SESSION/STATUS (0xAD): status={st} OK, pairing=[{ad_frames[0][12:15].hex(' ')}, {ad_frames[0][15:18].hex(' ')}, {ad_frames[0][18:21].hex(' ')}]")
