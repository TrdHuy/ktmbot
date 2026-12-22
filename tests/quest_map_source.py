"""TargetMapCode/DestMapCode meaning from KT_AutoPath/AutoPath.xml <MapGroup>.

Negative codes are map groups, 0 names no map, positive codes are one map. The
client resolves them the same way (AutoPathXML.cs, KTGlobal_Quest.cs).
"""
from pathlib import Path
import xml.etree.ElementTree as ET


def map_groups(bundle):
    root = ET.parse(Path(bundle)/'resources/Config/Config/KT_AutoPath/AutoPath.xml').getroot()
    groups = {}
    for entry in root.findall('./MapGroup/Group'):
        code, maps = int(entry.attrib['ID']), [int(x) for x in entry.attrib['MapList'].split(';')]
        if code >= 0 or code in groups or not maps or min(maps) <= 0 or len(set(maps)) != len(maps):
            raise RuntimeError('invalid AutoPath map group')
        groups[code] = tuple(maps)
    if not groups:
        raise RuntimeError('AutoPath has no map groups')
    return groups


def admits(bundle, code, map_id):
    """Whether a quest map code can mean map_id; an unknown group admits nothing."""
    if map_id <= 0:
        return False
    return code in (0, map_id) if code >= 0 else map_id in map_groups(bundle).get(code, ())


def group_table(bundle):
    """map-groups.txt for the worker: '<group> <map> <map> ...' per line."""
    return ''.join(f'{code} {" ".join(map(str, maps))}\n' for code, maps in sorted(map_groups(bundle).items()))
