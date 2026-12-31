#!/usr/bin/env python3

import os
import sys
import json
import urllib.request


# WHATWG의 엔티티 목록을 읽어 src/entity.c에서 사용하는 C 배열을 표준 출력으로 만든다.
url_str = "https://html.spec.whatwg.org/entities.json"

with urllib.request.urlopen(url_str) as url:
    entities = json.load(url)

records = []

for name in entities:
    # 파서가 끝에 세미콜론이 있는 표기만 인식하므로 생략형은 제외한다.
    if name[-1] != ';':
        continue

    codepoints = entities[name]["codepoints"]

    # ENTITY 구조체의 배열은 코드 포인트 두 개까지만 담는다. 그보다 길면 조용히 자르지 않고
    # 생성을 중단한다.
    if len(codepoints) > 2:
        print('Entity {} needs {} codepints; may need to update the .c code '
                ' accordingly.'.format(name, len(codepoints)), file=sys.stderr)
        sys.exit(1)

    # 코드 포인트가 하나뿐이면 사용하지 않는 두 번째 칸에 0을 넣는다.
    while len(codepoints) < 2:
        codepoints.append(0)

    codepoints_str = map(str, codepoints)
    records.append("    { \"" + name + "\", { " + ", ".join(codepoints_str) + " } }")

# entity_lookup()의 이진 탐색이 올바르게 동작하려면 이름순으로 정렬해야 한다.
records.sort()

sys.stdout.write("static const ENTITY ENTITY_MAP[] = {\n")
sys.stdout.write(",\n".join(records))
sys.stdout.write("\n};\n\n")
