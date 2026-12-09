"""Build separate local-install and ficsit.app archives for Steam CL 523335."""
import argparse
import json
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile


def package(previous, dll, destination):
    source = Path(__file__).resolve().parents[1]
    descriptor = (source / "LivestreamIntegration.uplugin").read_bytes()
    info = json.loads(descriptor)
    if (info["SemVersion"], info["GameVersion"]) != ("2.0.2", ">=523335 <523336"):
        raise ValueError("Incorrect release or game build")
    if [entry["Name"] for entry in info["Modules"]] != ["FactoryLive"]:
        raise ValueError("Only the FactoryLive module is expected")
    manifest = "Binaries/Win64/FactoryGameSteam-Win64-Shipping.modules"
    with ZipFile(previous) as archive:
        previous_info = json.loads(archive.read("FactoryLive/FactoryLive.uplugin"))
        if previous_info["SemVersion"] != "2.0.2" or previous_info["GameVersion"] != info["GameVersion"]:
            raise ValueError("Expected the previous FactoryLive 2.0.2 Steam 523335 local-install archive")
        payload = {name: archive.read("FactoryLive/" + name)
                   for name in [manifest, "Bridge/node.exe", "Bridge/NODE-LICENSE.txt"]}
    if json.loads(payload[manifest]) != {"BuildId": "SML", "Modules": {"FactoryLive": dll.name}}:
        raise ValueError("Unexpected native module manifest")
    payload["LivestreamIntegration.uplugin"] = descriptor
    payload["Config/PluginSettings.ini"] = (source / "Config/PluginSettings.ini").read_bytes()
    payload["Binaries/Win64/FactoryGameSteam-FactoryLive-Win64-Shipping.dll"] = dll.read_bytes()
    for name in ["bridge.config.json", "bridge.mjs", "mob-catalog.cjs", "streamerbot.mjs"]:
        payload["Bridge/" + name] = (source / "Bridge" / name).read_bytes()
    for prefix, suffix in [("Windows/", "_SMR_Upload"), ("LivestreamIntegration/", "")]:
        output = destination / ("LivestreamIntegration_2.0.2_Steam-523335" + suffix + ".zip")
        with ZipFile(output, "w", ZIP_DEFLATED, compresslevel=5) as archive:
            for name, data in sorted(payload.items()):
                archive.writestr(prefix + name, data)
        with ZipFile(output) as archive:
            assert set(archive.namelist()) == {prefix + name for name in payload}
            assert archive.testzip() is None
            for name, data in payload.items():
                assert archive.read(prefix + name) == data, name
        print(output.name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("previous", type=Path)
    parser.add_argument("dll", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    package(args.previous, args.dll, args.destination)
