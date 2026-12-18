#!/usr/bin/env python3
"""Reduce a throwaway Portable QA artifact to starter map 6 for login smoke tests."""
import argparse
import shutil
import xml.etree.ElementTree as ET
from pathlib import Path

parser = argparse.ArgumentParser()
parser.add_argument('qa_root', type=Path)
args = parser.parse_args()
config = args.qa_root / 'resources/Config/Config/KT_Map/MapConfig.xml'
assert config.exists(), f'Not an extracted Portable QA root: {config}'
backup = config.with_suffix('.xml.full-backup')
if not backup.exists():
    if len(ET.parse(config).getroot().findall('Map')) <= 1:
        raise SystemExit('Already filtered: full source config was not found; use fresh QA extraction')
    shutil.copy2(config, backup)
root = ET.parse(backup).getroot()
before = len(root.findall('Map'))
assert before > 1, 'Full QA backup already missing; do not claim to preserve all maps'
for node in list(root):
    if node.tag == 'Map' and node.attrib.get('ID') != '6':
        root.remove(node)
assert len(root.findall('Map')) == 1, 'Map ID 6 missing'
ET.ElementTree(root).write(config, encoding='utf-8', xml_declaration=True)
print(f'QA-only map filter: {before} maps -> map 6; full config backed up at {backup}')
