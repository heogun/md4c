#!/usr/bin/env python3
# -*- coding: utf-8 -*-

import sys
from difflib import unified_diff
import argparse
import re
import json
from prog import Prog
from normalize import normalize_html

# 실행할 프로그램과 명세 파일, 예제 필터와 HTML 비교 방식을 명령행에서 선택한다.
parser = argparse.ArgumentParser(description='Run Markdown tests.')
parser.add_argument('-p', '--program', dest='program', nargs='?', default=None,
        help='program to test')
parser.add_argument('-s', '--spec', dest='spec', nargs='?', default='spec.txt',
        help='path to spec')
parser.add_argument('-P', '--pattern', dest='pattern', nargs='?',
        default=None, help='limit to sections matching regex pattern')
parser.add_argument('--no-normalize', dest='normalize',
        action='store_const', const=False, default=True,
        help='do not normalize HTML')
parser.add_argument('-d', '--dump-tests', dest='dump_tests',
        action='store_const', const=True, default=False,
        help='dump tests in JSON format')
parser.add_argument('--debug-normalization', dest='debug_normalization',
        action='store_const', const=True,
        default=False, help='filter stdin through normalizer for testing')
parser.add_argument('-n', '--number', type=int, default=None,
        help='only consider the test with the given number')
args = parser.parse_args(sys.argv[1:])

# 터미널의 기본 인코딩과 무관하게 결과를 UTF-8로 출력한다.
def out(str):
    sys.stdout.buffer.write(str.encode('utf-8')) 

# 원본 명세로 돌아가 확인할 수 있도록 예제 번호와 줄 범위, 절 이름을 표시한다.
def print_test_header(test):
    out("Example %d (lines %d-%d) %s\n"
        % (test['example'], test['start_line'], test['end_line'], test['section']))

# 예제 하나를 변환한 뒤 프로그램 실행 오류와 HTML 불일치를 서로 다른 결과로 기록한다.
def do_test(test, normalize, prev_result):
    prog = Prog(cmdline=args.program, default_options=test['cmdline_options'])
    [retcode, actual_html_bytes, err]= prog.to_html(test['markdown'])
    if retcode != 0:
        if prev_result != 'error':
            print_test_header(test)
            out("program returned error code %d\n" % retcode)
            sys.stdout.buffer.write(err)
        return 'error'

    expected_html = test['html']

    try:
        actual_html = actual_html_bytes
    except UnicodeDecodeError as e:
        if prev_result != 'fail':
            print_test_header(test)
            out(test['markdown'] + '\n')
            out("Unicode error: " + str(e) + '\n')
            out("Expected: " + repr(expected_html) + '\n')
            out("Got:      " + repr(actual_html_bytes) + '\n')
            out('\n')
        return 'fail'

    # 표기 차이를 무시할 때는 실제 결과와 기대값 양쪽에 같은 정규화 규칙을 적용한다.
    if normalize:
        actual_html = normalize_html(actual_html) + '\n'
        expected_html = normalize_html(expected_html) + '\n'

    if actual_html != expected_html:
        if prev_result != 'fail':
            print_test_header(test)
            out(test['markdown'] + '\n')
            # 줄바꿈을 보존한 채 두 결과가 다른 부분을 unified diff 형식으로 출력한다.
            expected_html_lines = expected_html.splitlines(True)
            actual_html_lines = actual_html.splitlines(True)
            for diffline in unified_diff(expected_html_lines, actual_html_lines,
                            "expected HTML", "actual HTML"):
                out(diffline)
            out('\n')
        return 'fail'

    if prev_result and prev_result != 'pass':
        print_test_header(test)
        print('fixed!')

    return 'pass'

# 명세의 예제 블록에서 입력, 예상 HTML, 선택적인 실행 옵션을 추출한다.
def get_tests(specfile):
    line_number = 0
    start_line = 0
    end_line = 0
    example_number = 0
    markdown_lines = []
    html_lines = []
    cmdline_lines = []
    state = 0  # 0은 일반 문서, 1은 마크다운, 2는 HTML, 3은 실행 옵션
    headertext = ''
    tests = []
    no_normalize = 0

    header_re = re.compile('#+ ')

    with open(specfile, 'r', encoding='utf-8', newline='\n') as specf:
        for line in specf:
            line_number = line_number + 1
            l = line.strip()
            # 백틱 32개로 여는 예제에서만 입력 수집을 시작한다.
            if re.match("`{32} example( [a-z]{1,})?", l):
                state = 1
                if re.search("\\[no-normalize\\]", l):
                    no_normalize = 1
            elif state >= 2 and l == "`" * 32:
                state = 0
                example_number = example_number + 1
                end_line = line_number
                # 명세 안의 화살표는 눈으로 확인할 수 있게 표시한 탭이므로 실제 탭 문자로
                # 복원한다.
                tests.append({
                    "markdown":''.join(markdown_lines).replace('→',"\t"),
                    "html":''.join(html_lines).replace('→',"\t"),
                    "no_normalize": no_normalize,
                    "cmdline_options":''.join(cmdline_lines),
                    "example": example_number,
                    "start_line": start_line,
                    "end_line": end_line,
                    "section": headertext,})
                start_line = 0
                markdown_lines = []
                html_lines = []
                cmdline_lines = []
                no_normalize = 0
            # 마침표 하나만 있는 줄은 입력, 기대값, 옵션 사이의 경계다.
            elif l == ".":
                state += 1
            elif state == 1:
                if start_line == 0:
                    start_line = line_number - 1
                markdown_lines.append(line)
            elif state == 2:
                html_lines.append(line)
            elif state == 3:
                cmdline_lines.append(line)
            elif state == 0 and re.match(header_re, line):
                headertext = header_re.sub('', line).strip()
    return tests

if __name__ == "__main__":
    if args.debug_normalization:
        out(normalize_html(sys.stdin.read()))
        exit(0)

    all_tests = get_tests(args.spec)

    # 절 이름의 정규식과 예제 번호로 실행 대상을 좁힌다.
    if args.pattern:
        pattern_re = re.compile(args.pattern, re.IGNORECASE)
    else:
        pattern_re = re.compile('.')
    tests = [ test for test in all_tests if re.search(pattern_re, test['section'])
                and (not args.number or test['example'] == args.number) ]
    # 예제 구조만 확인할 때는 변환 프로그램을 실행하지 않고 JSON을 내보낸다.
    if args.dump_tests:
        out(json.dumps(tests, ensure_ascii=False, indent=2))
        exit(0)
    else:
        skipped = len(all_tests) - len(tests)
        result_counts = {'pass': 0, 'fail': 0, 'error': 0, 'skip': skipped}

        previous = {}

        results = {}

        for test in tests:
            result = do_test(test, args.normalize, previous.get(str(test['example'])))
            result_counts[result] += 1
            results[test['example']] = result

        # 불일치와 실행 오류를 합친 수가 종료 코드가 된다.
        out("{pass} passed, {fail} failed, {error} errored, {skip} skipped\n".format(**result_counts))
        exit(result_counts['fail'] + result_counts['error'])
