"""Run the CLI working-copy contract against a Debug or Release executable."""

import argparse
from pathlib import Path
import subprocess
import tempfile
import time
import wave


def run_cli(executable, args, commands=None, status=0):
    result = subprocess.run([executable, "--cli", *map(str, args)], input=commands or "",
                            capture_output=True, encoding="utf-8", timeout=60, check=False)
    assert result.returncode == status, (args, result.returncode, result.stdout, result.stderr)
    return result


def write(path, text, encoding="utf-8"):
    path.write_bytes(text.replace("\n", "\r\n").encode(encoding))


def row_id(output, key):
    return next(row.split("\t")[0] for row in output.splitlines()[1:]
                if row.split("\t")[1] == key)


def conflict(executable, entry, edit, marker, external_file, save):
    with tempfile.TemporaryDirectory(prefix="komapedit-cli-report-") as directory:
        out = Path(directory) / "stdout"
        err = Path(directory) / "stderr"
        with out.open("wb") as stdout, err.open("wb") as stderr, subprocess.Popen(
                [executable, "--cli", "--input", entry], stdin=subprocess.PIPE,
                stdout=stdout, stderr=stderr) as proc:
            proc.stdin.write((edit + "\n").encode())
            proc.stdin.flush()
            deadline = time.monotonic() + 20
            while True:
                output = out.read_bytes()
                if marker.encode() in output:
                    break
                if proc.poll() is not None or time.monotonic() >= deadline:
                    proc.kill()
                    raise AssertionError((edit, output, err.read_bytes()))
                time.sleep(0.03)
            outside = external_file.read_bytes() + b"# external edit\r\n"
            external_file.write_bytes(outside)
            proc.stdin.write((save + "\n").encode())
            proc.stdin.close()
            assert proc.wait(timeout=30) == 1
            assert b"changed" in err.read_bytes()
            assert external_file.read_bytes() == outside


def check_doc(executable, root):
    source = root / "main route 雪.txt"
    part = root / "part.txt"
    write(source, "BveTs Map 2.02:utf-8\n0;\n"
          "Station.Load('stations.csv');\nStructure.Load('structures.csv');\n"
          "Signal.Load('signals.csv');\nSound.Load('sounds.csv');\nSound3D.Load('sound3d.csv');\n"
          "$limit=90;\nSection.SetSpeedLimit(0,50,$limit,null);\ninclude 'part.txt';\n300;\n", "utf-8-sig")
    write(part, "BveTs Map 2.02:shift_jis\n25;\nDrawDistance.Change(1000); # 雪\n", "cp932")
    fields = {
        "station": ("stations.csv", "BveTs Station List 2.00:utf-8\nsta,Station,10:00,10:01,10,0,0,0,0,,,0,0\n",
                    ["stationKey=added", "stationName=Added", "arrivalTime=10:02", "depertureTime=10:03",
                     "stoppageTime=30", "defaultTime=", "signalFlag=0", "alightingTime=0", "passengers=0",
                     "arrivalSoundKey=", "depertureSoundKey=", "doorReopen=0", "stuckInDoor=0"]),
        "structure": ("structures.csv", "BveTs Structure List 2.00:utf-8\npole,model.x\n",
                      ["structureKey=added", "filePath=model.x"]),
        "signal": ("signals.csv", "BveTs Signal Aspects List 2.00:utf-8\naspect,pole\n,pole\n",
                   ["signalAspectKey=added", "mainStructureKeyCount=1", "glareStructureKeyCount=1",
                    "structureKey1=pole", "structureKey2=pole", "glareComment1=Glare"]),
        "sound": ("sounds.csv", "BveTs Sound List 2.00:utf-8\nsound,short.wav\n",
                  ["soundKey=added", "filePath=short.wav", "bufferCount="]),
        "sound3d": ("sound3d.csv", "BveTs Sound List 2.00:utf-8\nambient,short.wav\n",
                    ["soundKey=added", "filePath=short.wav", "bufferCount=2"]),
    }
    for filename, body, _ in fields.values():
        write(root / filename, body)
    (root / "model.x").write_bytes(Path(__file__).with_name("map_error_assets")
                                    .joinpath("texture-errors.x").read_bytes())
    with wave.open(str(root / "short.wav"), "wb") as audio:
        audio.setparams((1, 2, 8000, 0, "NONE", ""))
        audio.writeframes(b"\0\0" * 32)

    prefix = ["--input", source]
    original = source.read_bytes()
    listing = run_cli(executable, [*prefix, "element", "list", "--kind", "section.speedLimit"]).stdout
    limit = row_id(listing, "section.speedLimit")
    assert "null" in run_cli(executable, [*prefix, "element", "show", limit]).stdout
    update = f"element set {limit} --field values.1=55"
    session = run_cli(executable, prefix, f'{update}\nsource show "{source.name}"\nrevert map\nmap info\nexit\n')
    assert "Section.SetSpeedLimit(0,55,$limit,null)" in session.stdout and "dirty\t0" in session.stdout
    assert source.read_bytes() == original
    preview = run_cli(executable, [*prefix, *update.split()])
    assert "validated\t" in preview.stdout and source.read_bytes() == original

    part_id = row_id(run_cli(executable, [*prefix, "element", "list", "--kind", "drawDistance.change"]).stdout,
                     "drawDistance.change")
    batch = root / "group edits.txt"
    write(batch, f"{update}\nelement set {part_id} --field value=950\n", "utf-8-sig")
    run_cli(executable, [*prefix, "edit", "batch", batch, "--save"])
    assert source.read_bytes() == original.replace(b"0,50,$limit,null", b"0,55,$limit,null")
    assert part.read_bytes().decode("cp932") == "BveTs Map 2.02:shift_jis\r\n25;\r\nDrawDistance.Change(950); # 雪\r\n"
    write(batch, f"element set {limit} --field values.1=54\nelement set {part_id} --field value=bad\n")
    rejected = run_cli(executable, [*prefix, "edit", "batch", batch, "--save"], status=1)
    assert rejected.stderr and b"0,55,$limit,null" in source.read_bytes()

    add = ["element", "add", "beacon.put", "--field", "distance=50", "--field", "type=1",
           "--field", "section=0", "--field", "sendData=7", "--save"]
    run_cli(executable, [*prefix, *add])
    beacon = row_id(run_cli(executable, [*prefix, "element", "list", "--kind", "beacon.put"]).stdout, "beacon.put")
    run_cli(executable, [*prefix, "element", "delete", beacon, "--save"])
    assert b"Beacon.Put(" not in source.read_bytes()

    write(batch,
          "element add repeater --pair linked --field distance=175 --field method=Begin0 "
          "--field repeaterKey=linked --field trackKey=0 --field tilt=0 --field span=0 "
          "--field interval=5 --field structureKeys.count=1 --field structureKeys.0=pole\n"
          "element add repeater --pair linked --field distance=225 --field method=End --field repeaterKey=linked\n"
          "element add legacyFog.change --field distance=175 --field start=0 --field end=600 "
          "--field red=128 --field green=128 --field blue=128\n"
          "element add structure.put --field distance=175 --field structureKey=pole --field trackKey=0 "
          "--field x=1 --field y=0 --field z=0 --field rx=0 --field ry=0 --field rz=0 --field tilt=0 --field span=0\n")
    run_cli(executable, [*prefix, "edit", "batch", batch, "--save"])
    saved = source.read_bytes()
    assert saved.index(b"Repeater['linked'].Begin0(") < saved.index(b"Repeater['linked'].End();")
    assert b"Legacy.Fog(0,600,128,128,128);" in saved
    placement = row_id(run_cli(executable, [*prefix, "element", "list", "--kind", "structure.put"]).stdout, "structure.put")
    compact = [*prefix, "element", "set", placement, "--field", "method=Put0", "--save"]
    refused = run_cli(executable, compact, status=1)
    assert "--confirm-offset-loss" in refused.stderr and source.read_bytes() == saved
    run_cli(executable, [*compact, "--confirm-offset-loss"])
    assert b"Structure['pole'].Put0(" in source.read_bytes()

    for family, (filename, _, options) in fields.items():
        add = ["resource", "add", family, "--save"]
        for option in options:
            add.extend(["--field", option])
        run_cli(executable, [*prefix, *add])
        edit_id = row_id(run_cli(executable, [*prefix, "resource", "list", family]).stdout, "added")
        saved = (root / filename).read_bytes()
        preview = run_cli(executable, prefix,
                          f"resource set {family} {edit_id} --field comment=Pending\n"
                          f"resource show {family} {edit_id}\nrevert map\nresource show {family} {edit_id}\nexit\n")
        assert preview.stdout.count("\tPending\t") == 1 and (root / filename).read_bytes() == saved
        run_cli(executable, [*prefix, "resource", "set", family, edit_id, "--field", "comment=CLI 雪", "--save"])
        resource = run_cli(executable, [*prefix, "resource", "show", family, edit_id]).stdout
        assert "CLI 雪" in resource
        if family == "signal":
            assert "glareComment1\tGlare" in resource
        run_cli(executable, [*prefix, "resource", "delete", family, edit_id, "--save"])
        assert b"added" not in (root / filename).read_bytes()

    conflict(executable, source, f"element set {limit} --field values.1=60", "applied\t", source, "save map")
    return source


def check_orphan_transitions(executable, root):
    source = root / "transitions.txt"
    write(source, "BveTs Map 2.02:utf-8\n0;\nCurve.BeginTransition();\nGradient.BeginTransition();\n100;\n"
          "Curve.Begin(450,0.1);\nGradient.Begin(10);\n200;\nCurve.BeginTransition();\nGradient.BeginTransition();\n300;\n")
    original = source.read_bytes()
    prefix = ["--input", source, "element"]
    for family in ("curve", "gradient"):
        listing = run_cli(executable, [*prefix, "list", "--kind", family]).stdout
        paired, orphan = [row.split("\t")[0] for row in listing.splitlines()[1:] if "BeginTransition()" in row]
        run_cli(executable, [*prefix, "set", paired, "--field", "distance=15"])
        refused = run_cli(executable, [*prefix, "set", orphan, "--field", "distance=215", "--save"], status=1)
        assert "unpaired BeginTransition is read-only" in refused.stderr and source.read_bytes() == original


def check_scenario(executable, root, source):
    for name in ("second.txt", "third.txt"):
        write(root / name, "BveTs Map 2.02:utf-8\n100;\n200;\n")
    scenario = root / "service 雪.txt"
    write(scenario, f"BveTs Scenario 2.00:utf-8\nTitle = Test\nRoute = {source.name} * 2 | second.txt\n"
          "Vehicle = first.txt\n# trailing\n")
    prefix = ["--input", scenario]
    listing = run_cli(executable, [*prefix, "scenario", "candidate", "list", "route"]).stdout
    assert "second.txt\t1\t0\t0" in listing
    selected = [*prefix, "--route-index", "0"]
    original = scenario.read_bytes()
    limit = row_id(run_cli(executable, [*selected, "element", "list", "--kind", "section.speedLimit"]).stdout,
                   "section.speedLimit")
    blocked = run_cli(executable, selected, f"element set {limit} --field values.1=61\n"
                      "scenario candidate set route 0 --path second.txt\nsave scenario\n", status=1)
    assert "Save or revert the active Map" in blocked.stderr and scenario.read_bytes() == original
    active = run_cli(executable, selected,
                     "scenario set --field Title=Preview\nrevert scenario\n"
                     "scenario candidate set route 0 --path third.txt --implicit-weight\nsave scenario\nmap info\nexit\n")
    assert "route_reloaded\t" in active.stdout and "third.txt" in active.stdout
    assert b"Title = Test\r\nRoute = third.txt | second.txt" in scenario.read_bytes()
    commands = "scenario set --field Title=Pending\nscenario select 1"
    refused = run_cli(executable, selected, commands + "\n", status=1)
    assert "--discard" in refused.stderr
    switched = run_cli(executable, selected, commands + " --discard\nscenario show\nexit\n")
    assert "Title\tTest" in switched.stdout and "second.txt\t1\t0\t1" in switched.stdout
    run_cli(executable, [*prefix, "scenario", "candidate", "add", "vehicle", "--path", "new vehicle.txt",
                         "--weight", "3", "--before", "0", "--save"])
    assert b"Vehicle = new vehicle.txt * 3 | first.txt" in scenario.read_bytes()
    for _ in range(2):
        run_cli(executable, [*prefix, "scenario", "candidate", "delete", "vehicle", "0", "--save"])
    assert b"Vehicle = \r\n" in scenario.read_bytes()
    failed = run_cli(executable, [*selected, "scenario", "candidate", "set", "route", "0", "--path",
                                 "missing.txt", "--save"], status=1)
    assert "saved\t" in failed.stdout and "Scenario saved. Route reload failed" in failed.stderr
    assert b"Route = missing.txt | second.txt" in scenario.read_bytes()
    removed = run_cli(executable, [*prefix, "--route-index", "1"],
                      "scenario candidate delete route 1\nsave scenario\nscenario candidate list route\nmap info\n", status=1)
    assert "missing.txt\t1\t0\t0" in removed.stdout and "select a Scenario Route" in removed.stderr, (
        removed.stdout, removed.stderr)
    last = run_cli(executable, [*prefix, "scenario", "candidate", "delete", "route", "0", "--save"], status=1)
    assert "Keep at least one Route candidate" in last.stderr
    conflict(executable, scenario, "scenario set --field Title=Conflict", "Title\tConflict", scenario, "save scenario")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    exe = args.executable.resolve()
    assert "element" in run_cli(exe, ["--help"]).stdout
    assert run_cli(exe, ["unknown-command", "--help"], status=2).stderr
    stopped = run_cli(exe, [], "unknown-command\n--help\n", status=2)
    assert not stopped.stdout and stopped.stderr
    with tempfile.TemporaryDirectory(prefix="komapedit-cli-") as directory:
        root = Path(directory) / "雪 routes and lists"
        root.mkdir()
        source = check_doc(exe, root)
        check_orphan_transitions(exe, root)
        check_scenario(exe, root, source)
    print(f"CLI working-copy contract passed for {exe}")


if __name__ == "__main__":
    main()
