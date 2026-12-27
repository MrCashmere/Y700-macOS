# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Generate a model-wide QRD sensor registry exclusively from pinned vendor defaults."""
from pathlib import Path
import hashlib
import json
import sys
from fetch import SRC, check

sys.path.insert(0, str(SRC/"y700_sdhc"))
from make_y700_sensor_pack import SOC, PREFIX, sensor_pack

FACTORY_SHA = "457ee64f2c0b8023471a77c28b0754f9d9048d3f3dd76c57175513eaf25b2f75"
BOARD = set("""
pakala_ccd_base pakala_dynamic_sensors pakala_irq pakala_power_0
pakala_lps22df_0 pakala_bu52053nvx_0 pakala_sx932x_0 pakala_icm4x6xa_0
pakala_qmc630x_0 pakala_lsm6dso_0 pakala_lsm6dsv_0 pakala_mn78xxx_0
pakala_mmc56x3x_0 pakala_aw963xx_0 pakala_aw963xx_0_sar_register pakala_qrd_default_sensors
sns_amd sns_aont sns_ccd_v1_0_amd sns_ccd_v3_1_walk
sns_ccd_v4_0_sensors sns_ccd_v5_0 sns_ccd_v6_0 sns_ccd_v5_1_te_cd_regs
sns_ccd_v6_0_te_cd_regs sns_ccd_v6_0_sensors sns_cm sns_device_orient
sns_diag_filter sns_direct_channel sns_distance_bound sns_dpc
sns_flight_md sns_fmv sns_gyro_cal sns_mag_cal
sns_offbody_detect_phone sns_pedometer sns_rmd sns_rotv
sns_smd sns_tilt sns_transport_ppe
""".split())


def merge(pairs):
    result = {}
    for key, item in pairs:
        if key in result and isinstance(item, dict):
            result[key].update(item)
        else:
            result[key] = item
    return result


def encode(obj):
    return json.dumps(obj, ensure_ascii=False, separators=(",", ":")).encode()


def factory(vendor):
    sensors = vendor/"etc/sensors"
    cfg = sensors/"config"
    names = [s for s in (cfg/"json.lst").read_text().splitlines()
             if Path(s).name == s and (cfg/s).is_file()]
    selected = [s for s in names if s.removesuffix(".json") in BOARD]
    check(len(names) == len({s.casefold() for s in names}) == 133
          and len(selected) == len(BOARD) == 43
          and {s.removesuffix(".json") for s in selected} == BOARD, "TB322FC vendor list")
    records, owners = {}, {}

    def group(file, key, fields):
        owner = owners.setdefault(key, file+"."+key)
        row = json.loads(records[owner])[key] if owner in records else {}
        for k, v in fields.items():
            if k.startswith("."):
                group(file, key+k, v)
                row[k[1:]] = dict(type="grp", ver="0", data="")
                continue
            if isinstance(v, dict) and v.get("type") in ("int", "flt"):
                raw = v["data"]
                if raw.lower().startswith("0x") or v["type"] == "int":
                    v = dict(v, data=str(int(raw, 16 if raw.lower().startswith("0x") else 10)))
            row[k] = v
        records[owner] = encode({key: row})

    for name in selected + ["sns_dae.json"]:
        obj = json.loads((cfg/name).read_bytes(), object_pairs_hook=merge)
        spec = obj.pop("config", {})
        for key in ("hw_platform", "soc_id"):
            check(SOC[key] in spec.get(key, [SOC[key]]), name)
        for key, fields in obj.items():
            group(name, key, fields)
    check(len(records) == 291, "sensor groups")
    meta = {k: dict(type="int", ver="0", data="1230768000") for k in names}
    records["sns_reg_config"] = encode({"sns_reg_config": {"owner": "NA", **meta}})
    files = {PREFIX+"sns_reg_version": b"version=1", PREFIX+"registry/DIR": b"DIR",
             PREFIX+"registry/sensors_registry": b"",
             PREFIX+"parsed_file_list.csv": ("\n".join(records)+"\n").encode()}
    files.update({PREFIX+"registry/"+k: v for k, v in records.items()})
    files.update({"/sys/devices/soc0/"+k: (v+"\n").encode() for k, v in SOC.items()})
    for p in [sensors/"sns_reg_config", *cfg.rglob("*")]:
        check(not p.is_symlink(), "unexpected sensor link")
        if p.is_file():
            files["/vendor/etc/sensors/"+p.relative_to(sensors).as_posix()] = p.read_bytes()
    blob = sensor_pack.pack(files)
    check(hashlib.sha256(blob).hexdigest() == FACTORY_SHA, "unexpected factory pack")
    return blob


def write(vendor, dest):
    blob = factory(vendor)
    wave = (vendor/"firmware/haptic_ram.bin").read_bytes()
    check(hashlib.sha256(wave).hexdigest() == "84598d2a5130f7fe6bccba5cfbcafa1341d2d5bfe2f7d1361142cb78783ce79d",
          "unexpected waveform")
    (dest/"erhai-sensors.pack").write_bytes(blob)
    (dest/"wave.inc").write_text(",".join(map(str, wave)))
    print("PASS vendor-only sensor defaults, 291 groups, no persist inputs")
