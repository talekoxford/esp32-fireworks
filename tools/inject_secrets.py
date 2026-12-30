# Injects Wi-Fi creds (secrets/wifi.txt: line1 SSID, line2 password) and the OTA password
# (secrets/ota_password.txt) as compile-time defines. Values are never printed.
import os
Import("env")
root = env["PROJECT_DIR"]
def rd(p):
    return open(p).read().splitlines() if os.path.exists(p) else []
wifi = rd(os.path.join(root, "secrets", "wifi.txt"))
ota = rd(os.path.join(root, "secrets", "ota_password.txt"))
defs = []
if len(wifi) >= 1 and wifi[0].strip():
    defs.append(("WIFI_SSID_BUILD", env.StringifyMacro(wifi[0].strip())))
    defs.append(("WIFI_PASS_BUILD", env.StringifyMacro(wifi[1] if len(wifi) > 1 else "")))
if not ota or not ota[0].strip():
    raise SystemExit("secrets/ota_password.txt missing: refusing to build OTA without a password")
defs.append(("OTA_PASSWORD", env.StringifyMacro(ota[0].strip())))
env.Append(CPPDEFINES=defs)
print("secrets: wifi creds %s, OTA password set" % ("present" if len(defs) > 1 else "absent"))
