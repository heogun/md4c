#!/usr/bin/env python3

import glob
import os
import shutil
import sys
import tempfile
import unittest
from unittest.mock import patch
from prog import Prog


# 테스트 실행기가 프로그램 경로와 사용자가 지정한 옵션을 구분하는지 확인한다.
class ProgramTests(unittest.TestCase):
    def setUp(self):
        # 경로를 공백으로 잘못 나누면 검사가 실패하도록 일부러 공백이 포함된 임시 디렉터리를
        # 만든다.
        directory = tempfile.TemporaryDirectory(prefix='md4c prog ')
        self.addCleanup(directory.cleanup)
        self.directory = directory.name
        suffix = '.exe' if os.name == 'nt' else ''
        self.program = os.path.join(self.directory, 'md2html' + suffix)
        # Windows에서는 실행 파일과 DLL을 복사한다. 다른 환경에서는 실행 파일을 가리키는
        # 심볼릭 링크를 둔다.
        if os.name == 'nt':
            shutil.copy2(program, self.program)
            directories = [os.path.dirname(program),
                           os.path.join(os.path.dirname(program), '..', 'src')]
            for directory in directories:
                for library in glob.glob(os.path.join(directory, '*.dll')):
                    shutil.copy2(library, self.directory)
        else:
            os.symlink(program, self.program)

    # 경로에 공백이 있어도 기본 취소선 옵션이 정상적으로 적용되어야 한다.
    def test_executable_path_with_spaces(self):
        command = self.program[:-4] if os.name == 'nt' else self.program
        result = Prog(command, '--fstrikethrough').to_html('~~hello~~\n')
        result[1] = result[1].replace('\r\n', '\n')
        self.assertEqual(result, [0, '<p><del>hello</del></p>\n', b''])

    # 표 옵션을 직접 지정하면 기본 취소선 옵션은 적용되지 않아 물결표가 그대로 남아야 한다.
    def test_command_options_override_defaults(self):
        path = self.directory + os.pathsep + os.environ.get('PATH', '')
        with patch.dict(os.environ, {'PATH': path}):
            result = Prog('md2html --ftables', '--fstrikethrough').to_html(
                '~~hello~~\n')
        result[1] = result[1].replace('\r\n', '\n')
        self.assertEqual(result, [0, '<p>~~hello~~</p>\n', b''])


if __name__ == '__main__':
    # 첫 인자로 받은 실행 파일 경로를 빼고 나머지 인자만 unittest에 넘긴다.
    program = os.path.abspath(sys.argv.pop(1))
    if os.name == 'nt' and not program.lower().endswith('.exe'):
        program += '.exe'
    unittest.main()
