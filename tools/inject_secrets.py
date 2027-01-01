# Injects the OTA password (secrets/ota_password.txt) as a compile-time define.
# Values are never printed.
import os
Import("env")
root = env["PROJECT_DIR"]
path = os.path.join(root, "secrets", "ota_password.txt")
ota = open(path).read().splitlines() if os.path.exists(path) else []
if not ota or not ota[0].strip():
    raise SystemExit("secrets/ota_password.txt missing: refusing to build OTA without a password")
env.Append(CPPDEFINES=[("OTA_PASSWORD", env.StringifyMacro(ota[0].strip()))])
print("secrets: OTA password set")
