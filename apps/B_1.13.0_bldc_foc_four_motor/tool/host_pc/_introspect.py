import pysoem
m = pysoem.Master()
m.open(r"\Device\NPF_{A202DFCB-D13A-49D2-9A1C-E2816E8EC11F}")
m.config_init()
sl = m.slaves[0]
names = [a for a in dir(sl) if not a.startswith("__")]
print("attrs:", names)
print("state=", sl.state)
print("has al_status:", hasattr(sl, "al_status"), getattr(sl, "al_status", None))
print("has al_status_code:", hasattr(sl, "al_status_code"))
m.close()
