#!/usr/bin/env python3
# -*- coding: utf-8 -*-

from subprocess import Popen, PIPE, TimeoutExpired
import platform
import os
import shutil

# 마크다운을 UTF-8로 인코딩해 표준 입력으로 보내고 종료 코드, HTML 문자열, 표준 오류 바이트를
# 돌려준다.
def pipe_through_prog(argv, text, timeout=None):
    p1 = Popen(argv, stdout=PIPE, stdin=PIPE, stderr=PIPE)
    try:
        [result, err] = p1.communicate(input=text.encode('utf-8'), timeout=timeout)
    except TimeoutExpired:
        # 시간 제한을 넘기면 자식 프로세스를 종료하고 남은 통신을 정리한 뒤 예외를 다시
        # 전달한다.
        p1.kill()
        p1.communicate()
        raise
    return [p1.returncode, result.decode('utf-8'), err]

# 여러 테스트가 같은 방식으로 변환 프로그램을 실행하도록 명령행 구성을 한곳에 모은다.
class Prog:
    def __init__(self, cmdline="md2html", default_options=[]):
        # 전체 문자열이 실행 파일 경로라면 공백도 파일 이름의 일부다. 경로로 찾지 못한
        # 경우에만 옵션을 분리한다.
        program = shutil.which(cmdline)
        if not program and os.name == 'nt':
            program = shutil.which(cmdline + '.exe')
        self.cmdline = [cmdline] if program else cmdline.split()
        if len(self.cmdline) <= 1:
            # 사용자가 옵션을 지정하지 않았을 때만 예제의 기본 옵션을 덧붙인다.
            if isinstance(default_options, str):
                self.cmdline += default_options.split()
            else:
                self.cmdline += default_options

    # 준비한 명령행으로 한 예제를 변환한다.
    def to_html(self, text, timeout=None):
        return pipe_through_prog(self.cmdline, text, timeout)
