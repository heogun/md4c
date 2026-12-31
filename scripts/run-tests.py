#!/usr/bin/env python3

import glob
import os
import subprocess
import sys


# 테스트 자료는 스크립트 위치를 기준으로 찾는다. 실행 파일 경로는 현재 빌드 디렉터리를 떠나기
# 전에 절대 경로로 저장한다.
argv0_dir = os.path.dirname(sys.argv[0])
project_dir = os.path.abspath(os.path.join(argv0_dir, ".."))
test_dir = os.path.join(project_dir, "test")
program = os.path.abspath(os.path.join("md2html", "md2html"))

if __name__ == "__main__":
    err_count = 0

    os.chdir(test_dir)

    # 본문 변환에 앞서 실행 파일 경로와 명령행 옵션을 올바르게 처리하는지 검사한다.
    print("Testing program invocation:")
    sys.stdout.flush()
    p = subprocess.run([sys.executable, "prog-tests.py", program])
    if p.returncode != 0:
        err_count += 1
    print()

    # 각 명세 파일의 예제를 따로 실행한다. 한 묶음이 실패해도 나머지 묶음을 계속 검사한다.
    for testsuite in glob.glob('*.txt'):
        print("Testing {}".format(testsuite))
        sys.stdout.flush()
        sys.stderr.flush()
        args = [
                sys.executable,
                "run-testsuite.py",
                "-s", testsuite,
                "-p", str(program)
        ]
        p = subprocess.run(args)
        if p.returncode != 0:
            err_count += 1
        print()

    # 마지막으로 길거나 중첩이 깊은 입력에서 변환 결과와 실행 시간을 확인한다.
    print("Testing pathological inputs:")
    sys.stdout.flush()
    sys.stderr.flush()
    args = [
            sys.executable,
            "pathological-tests.py",
            "-p", str(program)
    ]
    p = subprocess.run(args)
    if p.returncode != 0:
        err_count += 1

    # 실패한 테스트 묶음의 개수를 종료 코드로 전달한다.
    sys.exit(err_count)
