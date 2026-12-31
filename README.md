# MD4C 한글 주석판

[![MD4C 후원](https://img.shields.io/badge/Sponsor-MD4C-ea4aaa?logo=githubsponsors)](https://github.com/sponsors/mity)
[![codecov](https://codecov.io/gh/mity/md4c/graph/badge.svg)](https://codecov.io/gh/mity/md4c)
[![퍼징 현황](https://oss-fuzz-build-logs.storage.googleapis.com/badges/md4c.svg)](https://introspector.oss-fuzz.com/project-profile?project=md4c)
[![패키지 배포 현황](https://repology.org/badge/tiny-repos/md4c.svg)](https://repology.org/project/md4c/versions)
[![버전](https://img.shields.io/github/v/tag/mity/md4c?filter=v*.*.*&sort=semver)](https://github.com/mity/md4c/tags)

MD4C는 C로 작성한 작고 빠른 마크다운 파서다. 외부 라이브러리에 의존하지 않으며 [Blender](https://www.blender.org/), [LibreOffice](https://www.libreoffice.org/), [ONLYOFFICE](https://www.onlyoffice.com/), [Qt](https://www.qt.io/), [Stellarium](https://stellarium.org/) 등에서 사용한다.

이 저장소의 `ko-comments` 브랜치에는 파서와 HTML 렌더러, 명령행 도구, 빌드 및 테스트 코드에 한글 주석이 달려 있다. 짧은 문장을 HTML로 바꿔 보고, 별표 두 개가 어떻게 `<strong>` 태그로 바뀌는지 소스에서 따라가 보자.

[원본 저장소](https://github.com/mity/md4c) · [원본 이슈 목록](https://github.com/mity/md4c/issues) · [변경 이력](CHANGELOG.md) · [MIT 라이선스](LICENSE.md)

> [!NOTE]
> MD4C는 독립적으로 개발하고 유지하는 오픈 소스 프로젝트다. MD4C가 도움이 되었다면 [GitHub Sponsors](https://github.com/sponsors/mity)에서 원작자의 개발 활동을 후원할 수 있다.

[빌드와 실행](#빌드와-실행) · [코드 읽기](#소스-코드-읽는-순서) · [C 예제](#c-프로그램에서-사용하기) · [확장 문법](#마크다운-확장-문법) · [인코딩](#입력과-출력의-인코딩) · [FAQ](#자주-묻는-질문)

## 빌드와 실행

아래 명령은 Ubuntu와 Windows의 WSL Ubuntu에서 실행할 수 있다. C 컴파일러와 CMake 3.14 이상이 필요하다. Python 3은 테스트를 돌릴 때 쓴다. 도구가 이미 설치되어 있으면 설치 단계는 건너뛴다.

```sh
sudo apt update
sudo apt install git build-essential cmake python3
```

### 소스 받기

```sh
git clone -b ko-comments https://github.com/heogun/md4c.git
cd md4c
```

이미 저장소를 받았다면 `README.md`와 `CMakeLists.txt`가 있는 최상위 디렉터리에서 다음 단계부터 실행한다.

### 빌드하기

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
  -DBUILD_HTML_LIBRARY=ON -DBUILD_MD2HTML_EXECUTABLE=ON
cmake --build build --parallel
./build/md2html/md2html --version
```

첫 명령은 현재 디렉터리의 소스를 읽고 `build/`에 빌드 환경을 만든다. 두 번째 명령은 파서와 HTML 렌더러를 정적 라이브러리로 만들고 두 라이브러리를 사용하는 명령행 도구를 빌드한다.

| 생성 파일 | 역할 |
| --- | --- |
| `build/src/libmd4c.a` | 마크다운을 분석해 블록, 인라인 요소, 텍스트를 콜백에 전달한다. |
| `build/src/libmd4c-html.a` | 파서가 전달한 내용을 HTML로 변환한다. |
| `build/md2html/md2html` | 파일이나 표준 입력에서 마크다운을 읽어 HTML을 출력한다. |

파서만 필요하다면 위 명령에서 `BUILD_HTML_LIBRARY`와 `BUILD_MD2HTML_EXECUTABLE`을 모두 `OFF`로 바꾼다. 아래의 실행 예제와 테스트에는 `md2html`이 필요하다.

### 한글 문서 변환하기

```sh
printf '# 첫 문서\n\n안녕, **한글**!\n' | ./build/md2html/md2html
```

파일 이름을 생략하면 표준 입력을 읽는다. 기본 출력은 HTML 문서의 `<body>` 안에 들어갈 내용이다.

```html
<h1>첫 문서</h1>
<p>안녕, <strong>한글</strong>!</p>
```

이번에는 같은 파일을 두 가지 설정으로 변환해 취소선이 어떻게 바뀌는지 비교해 보자.

```sh
printf '# 변경 기록\n\n~~수정 전~~ 수정 후\n' > build/sample.md
./build/md2html/md2html build/sample.md
./build/md2html/md2html --github build/sample.md
```

첫 번째 실행에서는 `~~수정 전~~`이 그대로 남고, 두 번째 실행에서는 `<del>수정 전</del>`로 바뀐다. `--github`는 표, 취소선, 할 일 목록 등 여러 확장을 함께 켠다. 취소선만 켜려면 `--fstrikethrough`를 쓴다.

```sh
./build/md2html/md2html --github --full-html --html-title="변경 기록" \
  -o build/sample.html build/sample.md
```

`--full-html`은 문서 선언과 `<head>`, `<body>`를 붙인다. `-o`로 지정한 `build/sample.html`을 브라우저에서 열면 제목과 취소선을 확인할 수 있다. 전체 옵션은 `./build/md2html/md2html --help` 또는 [명령행 도구 매뉴얼](md2html/md2html.1)에서 확인한다.

### 테스트하기

```sh
(cd build && python3 ../scripts/run-tests.py)
```

[테스트 실행기](scripts/run-tests.py)는 **실행한 디렉터리**를 기준으로 `md2html/md2html`을 찾는다. 그래서 빌드 디렉터리 안에서 실행한다. 괄호로 묶었으므로 명령이 끝나면 원래 디렉터리로 돌아온다.

실행 파일 경로와 옵션 처리, [CommonMark 예제](test/spec.txt), 확장 문법, [회귀 테스트](test/regressions.txt), [길거나 복잡한 입력](test/pathological-tests.py)을 차례로 검사한다. 표 문법만 확인하려면 저장소 최상위에서 다음 명령을 실행한다.

```sh
python3 test/run-testsuite.py -p ./build/md2html/md2html -s test/spec-tables.txt
```

## 소스 코드 읽는 순서

첫 예제의 본문인 `안녕, **한글**!`만 따로 살펴보자. **블록**은 문단이나 목록처럼 문서의 구조를 이루는 단위다. **인라인 요소**는 문단 안의 강조나 링크처럼 본문의 일부를 감싸는 단위다. 파서는 이 두 종류의 경계를 찾고, 렌더러는 경계에 맞춰 태그를 출력한다.

| 순서 | 먼저 열어 볼 곳 | 확인할 내용 |
| --- | --- | --- |
| 1 | [src/md4c.h의 MD_PARSER](src/md4c.h#L347) | `enter_block`과 `leave_block`은 블록의 시작과 끝을, `enter_span`과 `leave_span`은 인라인 요소의 시작과 끝을 알린다. 실제 글자는 `text`가 받는다. |
| 2 | [md2html/md2html.c의 main()](md2html/md2html.c#L440) → [process_file()](md2html/md2html.c#L130) | 명령행 옵션과 파일을 읽고 입력 버퍼를 `md_html()`에 넘긴다. `--github`가 어떤 값으로 바뀌는지는 [cmdline_callback()](md2html/md2html.c#L373)에서 확인한다. |
| 3 | [src/md4c-html.c의 md_html()](src/md4c-html.c#L636) | HTML을 출력할 함수들을 `MD_PARSER`에 등록한 뒤 `md_parse()`를 호출한다. 여기서 파서의 콜백과 최종 HTML을 받는 출력 콜백을 구분해 둔다. |
| 4 | [src/md4c.c의 md_parse()](src/md4c.c#L7309) → [md_process_doc()](src/md4c.c#L7236) | `MD_CTX`에 한 문서의 상태를 준비한다. 문서의 줄을 먼저 모으고 참조 정의를 정리한 뒤 블록을 순회하는 순서를 살핀다. |
| 5 | [md_analyze_line()](src/md4c.c#L6577) → [md_process_line()](src/md4c.c#L7092) | 첫 함수는 한 줄의 유형과 본문 범위를 찾는다. 두 번째 함수는 이전 줄과 비교해 새 블록을 열거나 기존 블록에 줄을 보탠다. |
| 6 | [md_process_all_blocks()](src/md4c.c#L5567) → [md_process_leaf_block()](src/md4c.c#L5447) → [md_process_normal_block_contents()](src/md4c.c#L5317) | 저장한 블록을 읽다가 문단을 만나면 그 안의 텍스트를 인라인 분석에 넘긴다. |
| 7 | [md_analyze_inlines()](src/md4c.c#L4620) → [md_collect_marks()](src/md4c.c#L3225) → [md_analyze_emph()](src/md4c.c#L4135) | 별표처럼 문법상 의미가 있는 위치를 `MD_MARK` 배열에 모은다. 양쪽 별표 묶음이 짝을 이루면 강조 구간이 정해진다. |
| 8 | [md_process_inlines()](src/md4c.c#L4781) → [enter_span_callback()](src/md4c-html.c#L530)와 [text_callback()](src/md4c-html.c#L600) | 파서가 확정한 구간을 원문 순서대로 알리면 렌더러가 태그와 글자를 만든다. 마지막으로 [process_output()](md2html/md2html.c#L123)이 HTML 조각을 출력 버퍼에 모은다. |

### 한 문단의 콜백 따라가기

문서 전체를 여닫는 `MD_BLOCK_DOC`를 생략하면 위 문단의 콜백은 다음 순서로 이어진다. 오른쪽은 HTML 렌더러가 해당 시점에 내보내는 내용이다.

```text
enter_block(MD_BLOCK_P)          <p>
  text(MD_TEXT_NORMAL)           "안녕, "
  enter_span(MD_SPAN_STRONG)     <strong>
    text(MD_TEXT_NORMAL)         "한글"
  leave_span(MD_SPAN_STRONG)     </strong>
  text(MD_TEXT_NORMAL)           "!"
leave_block(MD_BLOCK_P)          </p>
```

여기서 별표 두 개는 텍스트로 출력되지 않는다. 파서가 두 묶음을 `MD_SPAN_STRONG`의 시작과 끝으로 해석했기 때문이다. 같은 콜백을 화면에 글자를 그리는 함수와 연결하면 HTML을 거치지 않고도 이 구간만 굵게 그릴 수 있다.

### 다음에 살펴볼 세 가지

- **문서 뒤에 정의한 링크를 앞에서 어떻게 찾을까?** [md_consume_link_reference_definitions()](src/md4c.c#L5753)가 정의를 모으고 [md_build_ref_def_hashtable()](src/md4c.c#L2010)이 검색용 표를 만든다. 그 뒤에 [md_is_link_reference()](src/md4c.c#L2539)가 본문 속 레이블로 주소와 제목을 찾는다.
- **코드 안의 세로줄이 왜 표를 나누지 않을까?** [md_process_table_row()](src/md4c.c#L5177)에서 `table_mode`가 켜진 상태로 인라인을 분석하는 부분을 본다. 코드나 링크가 먼저 차지한 기호를 제외하고 셀 경계를 찾는다.
- **`&copy;`는 언제 ©로 바뀔까?** 파서는 엔티티 원문을 넘긴다. [render_entity()](src/md4c-html.c#L214)가 [entity_lookup()](src/entity.c#L2182)으로 대응하는 유니코드 문자를 찾는다. 엔티티 표의 생성 과정은 [build_entity_map.py](scripts/build_entity_map.py)에 있다.

## C 프로그램에서 사용하기

MD4C는 [CommonMark 0.31.2](https://spec.commonmark.org/)의 적합성 테스트를 모두 통과하며 GitHub 스타일의 확장도 지원한다. Windows와 POSIX 환경에서 동작하고, 표준 C 라이브러리와 동적 메모리 할당을 지원하는 다른 플랫폼에도 이식할 수 있다.

### 마크다운 구조만 읽기

파서의 공개 진입점은 [md_parse()](src/md4c.h#L385) 하나다. `#include "md4c.h"`로 헤더를 포함하고 `-lmd4c`로 링크한다. 소스를 프로젝트에 직접 넣을 때는 [md4c.c](src/md4c.c)와 [md4c.h](src/md4c.h) 두 파일이면 된다.

1. `MD_PARSER`를 0으로 초기화하고 `flags`에 원하는 문법을 지정한다. 기본값 0은 CommonMark다.
2. 블록과 인라인 요소의 시작·종료를 받는 함수 네 개와 텍스트를 받는 함수 하나를 등록한다. `debug_log`는 필요할 때만 지정한다.
3. `md_parse(text, size, &parser, userdata)`에 **문서 전체**를 넘긴다. `userdata`는 각 콜백의 마지막 인자로 돌아오므로 문단 수나 출력 버퍼 등 호출 중에 공유할 상태를 담기에 좋다.

예를 들어 제목 목록이 필요하면 `enter_block`에서 `MD_BLOCK_H`를 만났을 때부터 `leave_block`에서 같은 블록을 닫을 때까지 `text`로 들어온 조각을 모은다. 제목 안에 링크나 강조가 있어도 그 안의 글자를 함께 받을 수 있다.

콜백은 계속 진행하려면 0을 반환한다. 콜백이 0 이외의 값을 반환하면 `md_parse()`는 파싱을 중단하고 그 값을 그대로 돌려준다. 정상적으로 끝나면 0, 내부 오류가 발생하면 -1을 반환한다.

### HTML로 변환하기

[md4c-html.h](src/md4c-html.h)의 `md_html()`은 HTML을 여러 조각으로 나눠 출력 콜백에 전달한다. 아래 예제를 `build/hello.c`에 UTF-8로 저장한다. `fwrite()`는 콜백이 알려 준 길이만큼만 출력하므로 문자열 끝에 NUL이 없어도 된다.

```c
#include <stdio.h>
#include "md4c-html.h"

static void write_html(const MD_CHAR *text, MD_SIZE size, void *userdata)
{
    FILE *out = userdata;
    fwrite(text, sizeof(*text), size, out);
}

int main(void)
{
    const char input[] = "안녕, **한글**!\n";
    int rc = md_html(input, sizeof(input) - 1, write_html, stdout,
                     MD_DIALECT_COMMONMARK, 0);
    return rc != 0 || fflush(stdout) != 0 || ferror(stdout);
}
```

앞에서 만든 정적 라이브러리를 사용해 컴파일한다. HTML 렌더러가 파서를 호출하므로 `-lmd4c-html` 뒤에 `-lmd4c`를 둔다.

```sh
cc -std=c99 -Isrc build/hello.c -Lbuild/src -lmd4c-html -lmd4c -o build/hello
./build/hello
```

실행하면 `<p>안녕, <strong>한글</strong>!</p>`가 출력된다. `sizeof(input) - 1`은 문자열 리터럴 끝의 NUL 한 바이트를 뺀 길이다. `input`이 배열이 아닌 포인터라면 실제 입력 길이를 별도로 전달해야 한다.

소스를 직접 포함할 때는 파서 두 파일에 [md4c-html.c](src/md4c-html.c), [md4c-html.h](src/md4c-html.h), [entity.c](src/entity.c), [entity.h](src/entity.h)를 더한다. `md_html()`의 마지막 두 인자는 각각 마크다운 문법을 고르는 파서 옵션과 HTML 출력 방식을 고르는 렌더러 옵션이다.

## 마크다운 확장 문법

기본값은 `MD_DIALECT_COMMONMARK`다. `MD_DIALECT_GITHUB`는 이 버전에서 자동 링크 세 종류와 표, 취소선, 할 일 목록, 알림, 각주를 함께 켠다. 명령행에서는 `--github` 또는 `--gfm`으로 같은 조합을 선택한다. 지원하는 확장이 늘어나면 이 묶음의 구성도 바뀔 수 있다.

개별 옵션은 C에서 비트 OR 연산으로 조합한다. 예를 들어 `MD_FLAG_TABLES | MD_FLAG_FOOTNOTES`는 명령행에서 `--ftables --ffootnotes`를 함께 쓴 것과 같다.

### 블록과 공백

| 파서 플래그 | md2html 옵션 | 동작 |
| --- | --- | --- |
| `MD_FLAG_TABLES` | `--ftables` | GitHub 형식의 표와 열 정렬을 인식한다. |
| `MD_FLAG_TASKLISTS` | `--ftasklists` | `- [ ] 할 일`과 `- [x] 완료`를 체크 상자로 표시한다. |
| `MD_FLAG_ADMONITIONS` | `--fadmonitions` | `> [!NOTE]` 등으로 시작하는 GitHub 형식의 알림을 인식한다. |
| `MD_FLAG_FOOTNOTES` | `--ffootnotes` | `[^note]`를 `[^note]: 설명`과 연결하고 인용된 각주를 첫 인용 순서로 문서 끝에 모은다. |
| `MD_FLAG_PERMISSIVEATXHEADERS` | `--fpermissive-atx-headers` | `###제목`처럼 `#` 뒤에 공백이 없는 제목도 허용한다. |
| `MD_FLAG_COLLAPSEWHITESPACE` | `--fcollapse-whitespace` | 일반 텍스트에서 연속된 공백 등을 공백 한 칸으로 줄인다. |
| `MD_FLAG_HARD_SOFT_BREAKS` | `--fhard-soft-breaks` | 일반 줄바꿈도 강제 줄바꿈으로 처리해 HTML에 `<br>`을 넣는다. |
| `MD_FLAG_PRESERVEBLANKLINES` | `--fpreserve-blank-lines` | 편집기에서 빈 줄 수를 유지할 수 있도록 연속된 빈 줄의 개수를 `MD_BLOCK_BLANK`로 알린다. HTML에서는 기본 구분에 필요한 한 줄을 뺀 나머지를 `<br>`로 표시한다. |

### 인라인 요소

| 파서 플래그 | md2html 옵션 | 예시와 동작 |
| --- | --- | --- |
| `MD_FLAG_STRIKETHROUGH` | `--fstrikethrough` | `~~취소~~`를 `<del>`로 표시한다. |
| `MD_FLAG_SUBSCRIPTS` | `--fsubscripts` | `H~2~O`의 2를 `<sub>`로 표시한다. 취소선과 함께 켜면 물결표 한 개는 아래 첨자, 두 개는 취소선에 쓴다. |
| `MD_FLAG_SUPERSCRIPTS` | `--fsuperscripts` | `x^2^`의 2를 `<sup>`로 표시한다. |
| `MD_FLAG_UNDERLINE` | `--funderline` | 밑줄 기호 `_`를 강조와 강한 강조 대신 밑줄 `<u>`에 사용한다. |
| `MD_FLAG_HIGHLIGHT` | `--fhighlight` | `==중요==`를 `<mark>`로 표시한다. |
| `MD_FLAG_INSERT` | `--finsert` | `++추가++`를 `<ins>`로 표시한다. |
| `MD_FLAG_SPOILERS` | `--fspoilers` | 세로줄 두 개씩으로 둘러싼 내용을 `<x-spoiler>`로 감싼다. |
| `MD_FLAG_LATEXMATHSPANS` | `--flatex-math` | `$x$`는 인라인 수식, `$$x$$`는 별도 표시 수식이다. 렌더러는 수식 원문을 `<x-equation>`에 담는다. |
| `MD_FLAG_WIKILINKS` | `--fwiki-links` | 위키 링크를 `<x-wikilink>`로 변환한다. |

스포일러는 `||숨길 내용||`처럼 쓴다. 위키 링크는 `[[문서]]`처럼 목적지만 쓰거나, `[[문서|표시할 글]]`처럼 세로줄 하나로 목적지와 표시할 글을 나눌 수 있다.

`<x-spoiler>`, `<x-equation>`, `<x-wikilink>`는 사용자 정의 태그다. 내용을 감추거나 수식을 조판하는 등 화면에 어떻게 보여 줄지는 애플리케이션에서 정한다.

### 자동 링크

| 파서 플래그 | md2html 옵션 | 동작 |
| --- | --- | --- |
| `MD_FLAG_PERMISSIVEURLAUTOLINKS` | `--fpermissive-url-autolinks` | 꺾쇠괄호로 감싸지 않은 `https://example.org`도 링크로 만든다. |
| `MD_FLAG_PERMISSIVEEMAILAUTOLINKS` | `--fpermissive-email-autolinks` | 꺾쇠괄호나 `mailto:`가 없는 `user@example.org`를 인식한다. |
| `MD_FLAG_PERMISSIVEWWWAUTOLINKS` | `--fpermissive-www-autolinks` | `www.example.org`처럼 스킴 없이 `www.`로 시작하는 주소에 `http://`를 붙인다. |
| `MD_FLAG_PERMISSIVEAUTOLINKS` | `--fpermissive-autolinks` | 위 세 가지를 모두 켠다. |

### 일부 문법 끄기

| 파서 플래그 | md2html 옵션 | 동작 |
| --- | --- | --- |
| `MD_FLAG_NOHTMLSPANS` | `--fno-html-spans` | 문장 안의 HTML 태그를 인라인 HTML로 해석하지 않는다. |
| `MD_FLAG_NOHTMLBLOCKS` | `--fno-html-blocks` | HTML 블록 인식을 끈다. |
| `MD_FLAG_NOHTML` | `--fno-html` | 인라인 HTML과 HTML 블록 인식을 모두 끈다. |
| `MD_FLAG_NOINDENTEDCODEBLOCKS` | `--fno-indented-code` | 들여쓰기로 시작하는 코드 블록을 끈다. 백틱이나 물결표로 여닫는 코드 블록은 계속 쓸 수 있다. |

## 입력과 출력의 인코딩

CommonMark에서는 어떤 유니코드 코드 포인트의 나열이든 유효한 문서다. MD4C의 대부분은 128 미만의 문자 값이 ASCII와 같다고 가정하고, 문법으로 해석하지 않은 내용은 그대로 텍스트 콜백에 넘긴다. 유니코드 정보가 필요한 작업은 크게 세 가지다.

1. **강조의 경계 찾기** — 별표나 밑줄 양옆의 글자가 공백인지 문장 부호인지에 따라 강조를 열거나 닫을 수 있는지가 달라진다.
2. **참조 링크 찾기** — 레이블을 비교할 때 유니코드 대소문자 접기(case folding)를 적용한다. 같은 이름을 다른 대소문자로 써도 정의를 찾을 수 있다.
3. **문자 참조 변환하기** — `&amp;`, `&#35;`, `&#xcab;` 등을 실제 문자로 바꾸는 일은 출력 인코딩을 아는 렌더러가 맡는다. HTML 렌더러에서 `MD_HTML_FLAG_VERBATIM_ENTITIES` 또는 명령행의 `--fverbatim-entities`를 쓰면 브라우저가 해석하도록 표기를 그대로 남긴다.

앞의 두 작업은 라이브러리를 빌드할 때 전처리기 매크로로 방식을 선택한다.

| 매크로 | 처리 방식 |
| --- | --- |
| `MD4C_USE_UTF8` | 기본값이다. UTF-8로 단어 경계를 찾고 레이블을 비교한다. 한글 문서에는 이 설정을 그대로 쓰면 된다. |
| `MD4C_USE_UTF16` | Windows에서 `MD_CHAR`가 `WCHAR`가 된다. 파서를 빌드할 때와 호출자가 `md4c.h`를 포함할 때 모두 정의해야 한다. 파서만 지원하므로 UTF-16을 쓰려면 렌더러를 직접 구현해야 한다. |
| `MD4C_USE_ASCII` | ASCII 범위에서만 공백과 문장 부호를 인식하고 영문 알파벳의 대소문자를 구별하지 않는다. |

## 자주 묻는 질문

### 다른 마크다운 파서와 어떤 점이 다른가?

MD4C는 문법 분석과 HTML 생성을 분리한다. 파서는 문서 전체를 입력받아 블록과 인라인 요소의 경계를 찾고, 그 결과를 호출자가 등록한 함수에 차례로 알린다. 이런 전달 방식을 푸시 모델이라고 한다. HTML 변환, 목차 추출, 화면 출력 중 무엇을 할지는 콜백에서 정한다.

문서 전체의 추상 구문 트리(AST)가 필요한 애플리케이션은 콜백을 받아 직접 트리를 구성할 수 있다. 콜백에서 바로 출력하면 트리를 만들고 보관하는 시간과 메모리를 아낄 수 있다. [원작자의 성능 비교 글](https://talk.commonmark.org/t/2520)에도 설계 배경이 소개되어 있다.

일부 파서는 특정 모양의 입력이 반복되면 처리 시간이 입력 길이의 제곱 이상으로 늘어난다. 외부에서 받은 문서를 처리할 때는 이런 지연이 서비스 거부로 이어질 수 있다. MD4C는 [까다로운 입력](test/pathological-tests.py)에서도 처리 시간이 입력 길이에 비례하거나 그에 가깝게 늘어나도록 설계했다. 이와 다른 동작이 발견되면 원본 프로젝트에서는 버그로 다룬다.

### 파서가 입력의 유효성을 검사하는가?

마크다운 문법이 완성되지 않아도 문서 전체를 오류로 처리하지 않는다. 예를 들어 닫는 별표가 없는 `**한글`은 일반 텍스트로 남는다.

MD4C는 임의의 바이트열을 받아들이므로 잘못된 UTF-8 바이트가 텍스트 콜백까지 전달될 수 있다. 올바른 UTF-8 문서만 받아야 한다면 `md_parse()`를 호출하기 전에 입력 전체를 검증한다.

### 왜 NUL로 끝나는 문자열 대신 포인터와 길이를 주고받는가?

문서 중간에도 `U+0000`이 올 수 있다. UTF-8에서는 이 문자가 값이 0인 바이트 하나이므로 `strlen()`으로 길이를 구하면 그 뒤의 내용을 놓친다. 파서는 NUL을 `MD_TEXT_NULLCHAR`로 따로 알려 렌더러가 대체 문자 `U+FFFD`로 처리할 수 있게 한다.

또한 조각마다 끝에 NUL을 붙이려면 그때마다 임시 버퍼에 복사해야 한다. MD4C는 가능한 경우 원문 안의 위치와 길이를 직접 전달한다. 길이는 `MD_CHAR` 단위다. 기본 UTF-8 빌드에서는 `한글`이 두 글자여도 길이는 6바이트다. 콜백이 끝난 뒤에도 필요한 데이터는 콜백 안에서 복사해 둔다.

## 문서와 유지 관리

- [파서 API](src/md4c.h)와 [HTML 변환 API](src/md4c-html.h)의 주석에서 인자, 콜백, 반환값을 확인할 수 있다.
- [원본 프로젝트 위키](https://github.com/mity/md4c/wiki)에는 더 자세한 설명이 있다. 일부 항목은 미완성이거나 현재 구현과 다를 수 있다.
- 원본 프로젝트는 테스트로 코드의 많은 부분을 확인하며 버그를 수정할 때 재발을 막는 예제를 추가한다. [Google OSS-Fuzz](https://google.github.io/oss-fuzz/)에서도 지속적으로 퍼징 테스트를 수행한다.

## MD4C를 사용하는 프로젝트

### 응용 프로그램과 라이브러리

| 프로젝트 | 용도 |
| --- | --- |
| [Blender](https://www.blender.org) | 오픈 소스 3D 제작 도구 |
| [imgui_md](https://github.com/mekhontsev/imgui_md) | [Dear ImGui](https://github.com/ocornut/imgui)용 마크다운 렌더러 |
| [LibreOffice](https://www.libreoffice.org/) | 오픈 소스 오피스 제품군 |
| [lnav](https://lnav.org/) | 마크다운도 표시할 수 있는 터미널 로그 뷰어 |
| [MarkDown Monolith Assembler](https://github.com/1Hyena/mdma) | 브라우저에서 읽을 책을 만드는 명령행 도구 |
| [Marknote](https://github.com/KDE/marknote) | KDE용 마크다운 노트 관리 앱 |
| [mdview](https://www.mdview.top/) | Windows, macOS, Android용 마크다운 뷰어 겸 편집기 |
| [Mdview MTX](https://github.com/step-/mdview) | GTK 기반 마크다운 뷰어와 명령행 변환 도구 |
| [ONLYOFFICE](https://www.onlyoffice.com/) | 오픈 소스 오피스 제품군 |
| [QOwnNotes](https://www.qownnotes.org/) | 마크다운과 ownCloud, Nextcloud 연동을 지원하는 일반 텍스트 메모 및 할 일 관리 도구 |
| [Qt](https://www.qt.io/) | 여러 플랫폼을 지원하는 C++ GUI 프레임워크 |
| [react-native-enriched-markdown](https://github.com/software-mansion-labs/react-native-enriched-markdown) | MD4C를 사용하는 React Native 마크다운 렌더러 |
| [Stellarium](https://stellarium.org) | 컴퓨터로 밤하늘을 관찰하는 오픈 소스 천체 투영 프로그램 |
| [Textosaurus](https://github.com/martinrotter/textosaurus) | Qt와 Scintilla를 사용하는 크로스 플랫폼 텍스트 편집기 |
| [8th](https://8th-dev.com/) | 여러 플랫폼을 지원하는 연결형 프로그래밍 언어 |

### 언어 바인딩과 이식판

- **바인딩** — Ruby용 [md4c gem](https://codeberg.org/gemmaro/ruby-md4c), [Lean](https://lean-lang.org/)용 [md4lean](https://github.com/acmepjz/md4lean), PHP용 [PECL MD4C](https://pecl.php.net/package/md4c), Python용 [PyMD4C](https://github.com/dominickpastore/pymd4c)가 있다.
- **이식판** — D 언어용 [commonmark-d](https://github.com/AuburnSounds/commonmark-d)와 WebAssembly용 [markdown-wasm](https://github.com/rsms/markdown-wasm)이 있다. [Microsoft.UI.Reactor](https://github.com/microsoft/microsoft-ui-reactor)에는 C# 이식판이 포함되어 있다.

## 원본 프로젝트 후원

MD4C는 누구나 무료로 사용할 수 있다. [GitHub Sponsors](https://github.com/sponsors/mity)를 통한 후원은 변화하는 마크다운과 CommonMark 명세 대응, 컴파일러와 플랫폼 호환성 유지, 새 확장 개발, 성능과 메모리 사용량 개선에 쓰인다. 테스트와 퍼징, 문서와 개발 도구 관리, 기여 코드 검토와 유지 보수에도 도움이 된다.

## 라이선스

MD4C에는 [MIT 라이선스](LICENSE.md)가 적용된다.
