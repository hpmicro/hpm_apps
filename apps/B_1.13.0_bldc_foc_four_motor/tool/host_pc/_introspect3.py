import pysoem, inspect
m = pysoem.Master()
m.open(r"\Device\NPF_{A202DFCB-D13A-49D2-9A1C-E2816E8EC11F}")
m.config_init()
sl = m.slaves[0]
for name in ("_fprd","_fpwr","_get_PO2SOconfig","setup_func","config_func"):
    a = getattr(sl, name, None)
    if a is None:
        print(name, "= MISSING")
        continue
    try:
        print(name, inspect.signature(a))
    except Exception as e:
        print(name, "sig?", e)
# try a tiny raw read of ESC DC control register 0x0980 (4 bytes)
try:
    r = sl._fprd(0x0980, 4)
    print("_fprd(0x0980,4) =", r.hex() if isinstance(r,(bytes,bytearray)) else r)
except Exception as e:
    print("_fprd err:", e)
m.close()
