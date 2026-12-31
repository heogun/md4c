#!/usr/bin/env python3

import os
import sys
import textwrap


# 파서가 대소문자 구분 없이 레이블을 비교할 때 쓸 유니코드 변환표를 만든다.
self_path = os.path.dirname(os.path.realpath(__file__));
f = open(self_path + "/unicode/CaseFolding.txt", "r")

status_list = [ "C", "F" ]

# 변환 결과가 한 글자, 두 글자, 세 글자인 경우를 각각 별도 사전에 저장한다.
folding_list = [ dict(), dict(), dict() ]

# 전체 대소문자 접기에는 공통 규칙(C)과 전체 변환 규칙(F)을 사용한다.
for line in f:
    comment_off = line.find("#")
    if comment_off >= 0:
        line = line[:comment_off]
    line = line.strip()
    if not line:
        continue

    raw_codepoint, status, raw_mapping, ignored_tail = line.split(";", 3)
    if not status.strip() in status_list:
        continue
    codepoint = int(raw_codepoint.strip(), 16)
    mapping = [int(it, 16) for it in raw_mapping.strip().split(" ")]
    mapping_len = len(mapping)

    if mapping_len in range(1, 4):
        folding_list[mapping_len-1][codepoint] = mapping
    else:
        assert(False)
f.close()


# index0에서 시작한 구간에 index 위치의 코드 포인트까지 포함할 수 있는지 검사한다.
# 입력과 출력이 모두 한 칸씩 증가하거나, 입력이 두 칸씩 증가하면서 각 출력이 입력보다 1 큰
# 경우만 압축할 수 있다. 결과가 여러 글자면 첫 글자 뒤의 나머지는 구간 전체에서 같아야 한다.
def is_range_compatible(folding, codepoint_list, index0, index):
    N = index - index0
    codepoint0 = codepoint_list[index0]
    codepoint1 = codepoint_list[index0+1]
    codepointN = codepoint_list[index]
    mapping0 = folding[codepoint0]
    mapping1 = folding[codepoint1]
    mappingN = folding[codepointN]

    # 첫 번째 형태는 입력과 출력의 첫 글자가 같은 간격으로 나란히 증가한다.
    if codepoint1 - codepoint0 == 1 and codepointN - codepoint0 == N                \
            and mapping1[0] - mapping0[0] == 1 and mapping1[1:] == mapping0[1:]     \
            and mappingN[0] - mapping0[0] == N and mappingN[1:] == mapping0[1:]:
        return True

    # 두 번째 형태는 서로 이웃한 대문자와 소문자 쌍이 반복된다.
    if codepoint1 - codepoint0 == 2 and codepointN - codepoint0 == 2 * N            \
            and mapping0[0] - codepoint0 == 1                                       \
            and mapping1[0] - codepoint1 == 1 and mapping1[1:] == mapping0[1:]      \
            and mappingN[0] - codepointN == 1 and mappingN[1:] == mapping0[1:]:
        return True

    return False


# 코드 포인트 열을 C 배열에 넣을 16진수 리터럴로 바꾼다.
def mapping_str(list, mapping):
    return ",".join("0x{:04x}".format(x) for x in mapping)

for mapping_len in range(1, 4):
    folding = folding_list[mapping_len-1]
    codepoint_list = list(folding)

    index0 = 0
    count = len(folding)

    records = list()
    data_records = list()

    # 현재 위치부터 같은 규칙이 이어지는 가장 긴 구간을 찾는다.
    while index0 < count:
        index1 = index0 + 1
        while index1 < count and is_range_compatible(folding, codepoint_list, index0, index1):
            index1 += 1

        if index1 - index0 > 2:
            # 세 항목 이상이면 양 끝만 저장해도 원래 값을 계산할 수 있다.
            records.append("R(0x{:04x},0x{:04x})".format(codepoint_list[index0], codepoint_list[index1-1]))
            data_records.append(mapping_str(data_records, folding[codepoint_list[index0]]))
            data_records.append(mapping_str(data_records, folding[codepoint_list[index1-1]]))
            index0 = index1
        else:
            # 짧은 구간은 압축할 이점이 없어 한 항목씩 기록한다.
            records.append("S(0x{:04x})".format(codepoint_list[index0]))
            data_records.append(mapping_str(data_records, folding[codepoint_list[index0]]))
            index0 += 1

    # 검색용 코드 포인트 표와 변환 결과 표에서 같은 인덱스가 서로 대응하도록 출력한다.
    sys.stdout.write("static const unsigned FOLD_MAP_{}[] = {{\n".format(mapping_len))
    sys.stdout.write("\n".join(textwrap.wrap(", ".join(records), 110,
                        initial_indent = "    ", subsequent_indent="    ")))
    sys.stdout.write("\n};\n")

    sys.stdout.write("static const unsigned FOLD_MAP_{}_DATA[] = {{\n".format(mapping_len))
    sys.stdout.write("\n".join(textwrap.wrap(", ".join(data_records), 110,
                        initial_indent = "    ", subsequent_indent="    ")))
    sys.stdout.write("\n};\n")



