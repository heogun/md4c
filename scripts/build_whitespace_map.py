#!/usr/bin/env python3

import os
import sys
import textwrap


# 유니코드 분류 자료로부터 src/md4c.c의 공백 판별에 쓸 표를 생성한다.
self_path = os.path.dirname(os.path.realpath(__file__));
f = open(self_path + "/unicode/DerivedGeneralCategory.txt", "r")

codepoint_list = []
category_list = [ "Zs" ]

# 주석과 빈 줄을 제외하고 공백 구분자(Zs) 범주에 속하는 항목만 추린다.
for line in f:
    comment_off = line.find("#")
    if comment_off >= 0:
        line = line[:comment_off]
    line = line.strip()
    if not line:
        continue

    char_range, category = line.split(";")
    char_range = char_range.strip()
    category = category.strip()

    if not category in category_list:
        continue

    # '..'로 주어진 범위는 양 끝을 포함한 개별 코드 포인트로 풀어 둔다.
    delim_off = char_range.find("..")
    if delim_off >= 0:
        codepoint0 = int(char_range[:delim_off], 16)
        codepoint1 = int(char_range[delim_off+2:], 16)
        for codepoint in range(codepoint0, codepoint1 + 1):
            codepoint_list.append(codepoint)
    else:
        codepoint = int(char_range, 16)
        codepoint_list.append(codepoint)
f.close()


# 범주별로 흩어진 항목을 숫자순으로 정렬하면 이웃한 값들을 다시 한 구간으로 묶을 수 있다.
codepoint_list.sort()


index0 = 0
count = len(codepoint_list)

records = list()
while index0 < count:
    index1 = index0 + 1
    while index1 < count and codepoint_list[index1] == codepoint_list[index1-1] + 1:
        index1 += 1

    if index1 - index0 > 1:
        # 연속 구간은 R에 시작값과 끝값만 기록한다.
        records.append("R(0x{:04x},0x{:04x})".format(codepoint_list[index0], codepoint_list[index1-1]))
    else:
        # 홀로 떨어진 값은 S 한 칸이면 된다.
        records.append("S(0x{:04x})".format(codepoint_list[index0]))

    index0 = index1

# 생성한 배열 선언을 표준 출력으로 보낸다.
sys.stdout.write("static const unsigned WHITESPACE_MAP[] = {\n")
sys.stdout.write("\n".join(textwrap.wrap(", ".join(records), 110,
                    initial_indent = "    ", subsequent_indent="    ")))
sys.stdout.write("\n};\n\n")
