"""
Post-generation: inject custom build configurations into SES .emProject file.

CSV format: Name,Defines
  Name    - configuration name shown in SES
  Defines - preprocessor defines, semicolon separated (e.g. BOARD_PORT0_USE_T1=0;BOARD_PORT1_USE_T1=0)

For each row:
  - Solution level: clones the Debug configuration with the new name
  - Project level: adds a <configuration> with c_preprocessor_definitions from CSV
"""

import sys
import os
import re
import csv


def main():
    if len(sys.argv) != 3:
        print(f"Usage: {sys.argv[0]} <emproject> <csv>")
        sys.exit(1)

    emproject = sys.argv[1]
    csv_path = sys.argv[2]

    if not os.path.exists(emproject):
        print(f"Error: {emproject} not found")
        sys.exit(1)
    if not os.path.exists(csv_path):
        print(f"Error: {csv_path} not found")
        sys.exit(1)

    with open(emproject, 'r', encoding='utf-8') as f:
        content = f.read()

    with open(csv_path, 'r', encoding='utf-8') as f:
        rows = list(csv.DictReader(f))

    if not rows:
        print("No configurations defined in CSV")
        return

    # --- 1. Solution level: clone Debug ---
    pattern_debug = r'<configuration\s*\n\s*Name="Debug"[^/]*/>'
    match = re.search(pattern_debug, content)
    if not match:
        print("Warning: no Debug configuration found at solution level")
        return
    debug_block = match.group()

    new_solution_blocks = []
    for row in rows:
        name = row['Name'].strip()
        block = debug_block.replace('Name="Debug"', f'Name="{name}"')
        new_solution_blocks.append(block)

    content = content.replace(debug_block, debug_block + '\n' + '\n'.join(new_solution_blocks))

    # --- 2. Project level: add configuration with defines ---
    # Find the last project-level <configuration .../> (search inside <project>)
    pattern_common = r'(<project[^>]*>.*?)(<configuration\s*\n\s*Name="Common"[^/]*/>)'
    # Actually, easier: find the end of the project-level Common config, insert after it
    # Pattern: find "<configuration Name="Common" .../>" that is inside <project>
    # We'll insert right before the first <folder> after the project-level Common config
    # Simple approach: insert before </project> tag
    project_end = '</project>'

    new_project_blocks = []
    for row in rows:
        name = row['Name'].strip()
        defines = row['Defines'].strip()
        block = (
            f'    <configuration\n'
            f'      Name="{name}"\n'
            f'      c_preprocessor_definitions="{defines}" />'
        )
        new_project_blocks.append(block)

    # Insert new project-level configs after the project-level Common config block
    # Search for project-level Common config (inside <project>, after the solution-level configs)
    # Strategy: find the <configuration Name="Common" block that is NOT at solution level
    # This is the one inside <project>, which typically has many more attributes
    idx = content.find(project_end)
    if idx == -1:
        print("Warning: </project> not found")
        return

    # Insert before </project>
    insert_block = '\n' + '\n'.join(new_project_blocks) + '\n'
    content = content[:idx] + insert_block + content[idx:]

    with open(emproject, 'w', encoding='utf-8') as f:
        f.write(content)

    count = len(rows)
    print(f"Done. {count} configuration(s) added to {emproject}")


if __name__ == '__main__':
    main()
