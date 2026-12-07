from pathlib import Path
import subprocess,sys
out=Path(sys.argv[1]); base=out.with_name("stage157-generated.h")
subprocess.run([sys.executable,str(Path(__file__).with_name("opto-stage157-generate.py")),str(base)],check=True)
s=base.read_text().replace("Stage157OptoCandidate","Stage184OptoCandidate").replace("opto-stage157-air.h","opto-stage184-air.h").replace("stage157::AirShelf","stage184::AirShelf")
out.write_text(s)
