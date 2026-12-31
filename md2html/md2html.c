/*
 * MD4C: Markdown parser for C
 * (https://github.com/mity/md4c)
 *
 * Copyright (c) 2016-2026 Martin Mitáš
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 * OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "md4c-html.h"
#include "cmdline.h"



/* 명령행에서 결정한 입력·출력 경로와 파서 및 렌더러 설정 */
static unsigned parser_flags = 0;
#ifndef MD4C_USE_ASCII
    static unsigned renderer_flags = MD_HTML_FLAG_DEBUG | MD_HTML_FLAG_SKIP_UTF8_BOM;
#else
    static unsigned renderer_flags = MD_HTML_FLAG_DEBUG;
#endif
static int want_fullhtml = 0;
static int want_xhtml = 0;
static int want_stat = 0;
static int want_replay_fuzz = 0;

static const char* html_title = NULL;
static const char* css_path = NULL;


/*******************************************
 *** 필요할 때 용량을 늘리는 메모리 버퍼 ***
 *******************************************/

/* 결과를 일단 메모리에 모은다. 이렇게 하면 변환에 걸린 시간을 파일 출력 시간과 분리해서
 * 측정할 수 있다. */

struct membuffer {
    char* data;
    size_t asize;
    size_t size;
};

/* 시작 용량만큼 공간을 마련하고 실제 사용 길이는 0으로 둔다. */
static void
membuf_init(struct membuffer* buf, MD_SIZE new_asize)
{
    buf->size = 0;
    buf->asize = new_asize;
    buf->data = malloc(buf->asize);
    if(buf->data == NULL) {
        fprintf(stderr, "membuf_init: malloc() failed.\n");
        exit(EXIT_FAILURE);
    }
}

/* 변환이 끝난 입력 또는 출력 버퍼의 메모리를 반환한다. */
static void
membuf_fini(struct membuffer* buf)
{
    if(buf->data)
        free(buf->data);
}

/* 더 많은 내용을 넣을 수 있도록 기존 데이터를 유지한 채 버퍼를 늘린다. */
static void
membuf_grow(struct membuffer* buf, size_t new_asize)
{
    buf->data = realloc(buf->data, new_asize);
    if(buf->data == NULL) {
        fprintf(stderr, "membuf_grow: realloc() failed.\n");
        exit(EXIT_FAILURE);
    }
    buf->asize = new_asize;
}

/* 새 조각이 들어갈 자리를 확보한 뒤 사용 중인 데이터 바로 뒤에 복사한다. */
static void
membuf_append(struct membuffer* buf, const char* data, MD_SIZE size)
{
    if(size > (size_t)-1 - buf->size) {
        fprintf(stderr, "membuf_append: size overflow.\n");
        exit(EXIT_FAILURE);
    }
    if(buf->asize < buf->size + size) {
        size_t new_asize = buf->size + buf->size / 2 + size;
        if(new_asize < buf->size + size)
            new_asize = buf->size + size;
        membuf_grow(buf, new_asize);
    }
    memcpy(buf->data + buf->size, data, size);
    buf->size += size;
}


/*******************************
 *** 파일 변환과 명령행 처리 ***
 *******************************/

/* md_html()이 보내는 HTML 조각을 userdata가 가리키는 출력 버퍼에 순서대로 모은다. */
static void
process_output(const MD_CHAR* text, MD_SIZE size, void* userdata)
{
    membuf_append((struct membuffer*) userdata, text, size);
}

/* 입력을 한 문서로 읽고 HTML로 변환한 다음 필요하면 문서 외곽 태그를 붙여 출력한다. */
static int
process_file(const char* in_path, FILE* in, FILE* out)
{
    size_t n;
    struct membuffer buf_in = {0};
    struct membuffer buf_out = {0};
    int ret = -1;
    clock_t t0, t1;
    unsigned p_flags = parser_flags;
    unsigned r_flags = renderer_flags;

    membuf_init(&buf_in, 32 * 1024);

    /* 파일을 여러 번에 나눠 읽어 입력 버퍼에 이어 붙인다. */
    while(1) {
        if(buf_in.size >= buf_in.asize)
            membuf_grow(&buf_in, buf_in.asize + buf_in.asize / 2);

        n = fread(buf_in.data + buf_in.size, 1, buf_in.asize - buf_in.size, in);
        if(n == 0)
            break;
        buf_in.size += n;
    }

    /* 입력 크기를 기준으로 태그와 문서 머리말, 꼬리말을 더할 여유를 둔다. */
    membuf_init(&buf_out, (MD_SIZE)(buf_in.size + buf_in.size/8 + 64));

    /* 테스트 입력 재생 모드에서는 앞의 두 정수를 설정값으로 읽고 나머지만 문서로
     * 처리한다. */
    if(want_replay_fuzz) {
        if(buf_in.size < 2 * sizeof(unsigned)) {
            fprintf(stderr, "File %s isn't valid fuzz test case.\n", in_path);
            ret = -1;
            goto out;
        }

        /* 테스트에 기록된 파서와 렌더러 설정을 적용한다. */
        p_flags = ((unsigned*)buf_in.data)[0];
        r_flags = ((unsigned*)buf_in.data)[1] | MD_HTML_FLAG_DEBUG;

        /* 설정값을 읽은 만큼 문서 시작 위치와 길이를 조정한다. */
        memmove(buf_in.data, buf_in.data + 2 * sizeof(unsigned),
                    buf_in.size - 2 * sizeof(unsigned));
        buf_in.size -= 2 * sizeof(unsigned);
    }

    /* md_html()이 변환 중 process_output()을 여러 번 호출해 결과를 누적한다. */
    t0 = clock();

    ret = md_html(buf_in.data, (MD_SIZE)buf_in.size, process_output,
                (void*) &buf_out, p_flags, r_flags);

    t1 = clock();
    if(ret != 0) {
        fprintf(stderr, "Parsing failed.\n");
        goto out;
    }

    /* 요청한 형식에 맞춰 완성한 HTML을 출력한다. */
    if(want_fullhtml) {
        if(want_xhtml) {
            fprintf(out, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
            fprintf(out, "<!DOCTYPE html PUBLIC \"-//W3C//DTD XHTML 1.1//EN\" "
                            "\"http://www.w3.org/TR/xhtml11/DTD/xhtml11.dtd\">\n");
            fprintf(out, "<html xmlns=\"http://www.w3.org/1999/xhtml\">\n");
        } else {
            fprintf(out, "<!DOCTYPE html>\n");
            fprintf(out, "<html>\n");
        }
        fprintf(out, "<head>\n");
        fprintf(out, "<title>%s</title>\n", html_title ? html_title : "");
        fprintf(out, "<meta name=\"generator\" content=\"md2html\"%s>\n", want_xhtml ? " /" : "");
#if !defined MD4C_USE_ASCII && !defined MD4C_USE_UTF16
        fprintf(out, "<meta charset=\"UTF-8\"%s>\n", want_xhtml ? " /" : "");
#endif
        if(css_path != NULL) {
            fprintf(out, "<link rel=\"stylesheet\" href=\"%s\"%s>\n", css_path, want_xhtml ? " /" : "");
        }
        fprintf(out, "</head>\n");
        fprintf(out, "<body>\n");
    }

    fwrite(buf_out.data, 1, buf_out.size, out);

    if(want_fullhtml) {
        fprintf(out, "</body>\n");
        fprintf(out, "</html>\n");
    }

    if(want_stat) {
        if(t0 != (clock_t)-1  &&  t1 != (clock_t)-1) {
            double elapsed = (double)(t1 - t0) / CLOCKS_PER_SEC;
            if (elapsed < 1)
                fprintf(stderr, "Time spent on parsing: %7.2f ms.\n", elapsed*1e3);
            else
                fprintf(stderr, "Time spent on parsing: %6.3f s.\n", elapsed);
        }
    }

    /* 여기까지 모든 단계가 끝났으면 성공이다. */
    ret = 0;

out:
    membuf_fini(&buf_in);
    membuf_fini(&buf_out);

    return ret;
}


static const CMDLINE_OPTION cmdline_options[] = {
    { 'o', "output",                        'o', CMDLINE_OPTFLAG_REQUIREDARG },
    { 'f', "full-html",                     'f', 0 },
    { 'x', "xhtml",                         'x', 0 },
    { 's', "stat",                          's', 0 },
    { 'h', "help",                          'h', 0 },
    { 'v', "version",                       'v', 0 },

    {  0,  "html-title",                    '1', CMDLINE_OPTFLAG_REQUIREDARG },
    {  0,  "html-css",                      '2', CMDLINE_OPTFLAG_REQUIREDARG },

    {  0,  "commonmark",                    'c', 0 },
    {  0,  "github",                        'g', 0 },
    {  0,  "gfm",                           'g', 0 },

    {  0,  "fadmonitions",                  'D', 0 },
    {  0,  "fcollapse-whitespace",          'W', 0 },
    {  0,  "ffootnotes",                    'N', 0 },
    {  0,  "fhard-soft-breaks",             'B', 0 },
    {  0,  "fhighlight",                    'M', 0 },
    {  0,  "finsert",                       'C', 0 },
    {  0,  "flatex-math",                   'L', 0 },
    {  0,  "fpermissive-atx-headers",       'A', 0 },
    {  0,  "fpermissive-autolinks",         'V', 0 },
    {  0,  "fpermissive-email-autolinks",   '@', 0 },
    {  0,  "fpermissive-url-autolinks",     'U', 0 },
    {  0,  "fpermissive-www-autolinks",     '.', 0 },
    {  0,  "fpreserve-blank-lines",         'Y', 0 },
    {  0,  "fspoilers",                     'P', 0 },
    {  0,  "fstrikethrough",                'S', 0 },
    {  0,  "fsubscripts",                   '~', 0 },
    {  0,  "fsuperscripts",                 '^', 0 },
    {  0,  "ftables",                       'T', 0 },
    {  0,  "ftasklists",                    'X', 0 },
    {  0,  "funderline",                    '_', 0 },
    {  0,  "fverbatim-entities",            'E', 0 },
    {  0,  "fwiki-links",                   'K', 0 },

    {  0,  "fno-html-blocks",               'F', 0 },
    {  0,  "fno-html-spans",                'G', 0 },
    {  0,  "fno-html",                      'H', 0 },
    {  0,  "fno-indented-code",             'I', 0 },

    /* 저장된 테스트 입력을 재생하는 내부 옵션이다. */
    {  0,  "replay-fuzz",                   'r', 0 },

    {  0,  NULL,                             0,  0 }
};

/* 지원하는 문법 확장과 출력 옵션을 사용 예와 함께 안내한다. */
static void
usage(void)
{
    printf(
        "Usage: md2html [OPTION]... [FILE]\n"
        "Convert input FILE (or standard input) in Markdown format to HTML.\n"
        "\n"
        "General options:\n"
        "  -o  --output=FILE    Output file (default is standard output)\n"
        "  -f, --full-html      Generate full HTML document, including header\n"
        "  -x, --xhtml          Generate XHTML instead of HTML\n"
        "  -s, --stat           Measure time of input parsing\n"
        "  -h, --help           Display this help and exit\n"
        "  -v, --version        Display version and exit\n"
        "\n"
        "Markdown dialect options:\n"
        "(note these are equivalent to some combinations of the flags below)\n"
        "      --commonmark     CommonMark (this is default)\n"
        "      --gfm            Github Flavored Markdown\n"
        "      --github         Same as --gfm\n"
        "\n"
        "Markdown extension options:\n"
        "      --fadmonitions   Enable admonitions\n"
        "      --fcollapse-whitespace\n"
        "                       Collapse non-trivial whitespace\n"
        "      --ffootnotes     Enable footnote references ([^label])\n"
        "      --fhard-soft-breaks\n"
        "                       Force all soft breaks to act as hard breaks\n"
        "      --fhighlight     Enable highlight spans (==text==)\n"
        "      --finsert        Enable insert spans (++text++)\n"
        "      --flatex-math    Enable LaTeX style mathematics spans\n"
        "      --fpermissive-atx-headers\n"
        "                       Allow ATX headers without delimiting space\n"
        "      --fpermissive-email-autolinks  \n"
        "                       Allow e-mail autolinks without '<', '>' and 'mailto:'\n"
        "      --fpermissive-url-autolinks\n"
        "                       Allow URL autolinks without '<', '>'\n"
        "      --fpermissive-www-autolinks\n"
        "                       Allow WWW autolinks without any scheme (e.g. 'www.example.com')\n"
        "      --fpermissive-autolinks\n"
        "                       Same as --fpermissive-email-autolinks --fpermissive-url-autolinks\n"
        "                       --fpermissive-www-autolinks\n"
        "      --fpreserve-blank-lines\n"
        "                       Render extra blank lines between blocks as <br>\n"
        "      --fspoilers      Enable spoiler spans (||hidden text||)\n"
        "      --fstrikethrough Enable strike-through spans (~~text~~)\n"
        "      --fsubscripts    Enable subscript spans (~text~)\n"
        "      --fsuperscripts  Enable superscript spans (^text^)\n"
        "      --ftables        Enable tables\n"
        "      --ftasklists     Enable task lists\n"
        "      --funderline     Enable underline spans\n"
        "      --fwiki-links    Enable wiki links\n"
        "\n"
        "Markdown suppression options:\n"
        "      --fno-html-blocks\n"
        "                       Disable raw HTML blocks\n"
        "      --fno-html-spans\n"
        "                       Disable raw HTML spans\n"
        "      --fno-html       Same as --fno-html-blocks --fno-html-spans\n"
        "      --fno-indented-code\n"
        "                       Disable indented code blocks\n"
        "\n"
        "HTML generator options:\n"
        "      --fverbatim-entities\n"
        "                       Do not translate entities\n"
        "      --html-title=TITLE Sets the title of the document\n"
        "      --html-css=URL   In full HTML or XHTML mode add a css link\n"
        "\n"
    );
}

/* 명령행 도구의 버전 정보를 표시한다. */
static void
version(void)
{
    printf("%d.%d.%d\n", MD_VERSION_MAJOR, MD_VERSION_MINOR, MD_VERSION_RELEASE);
}

static const char* input_path = NULL;
static const char* output_path = NULL;

/* 옵션 표의 식별자를 실제 설정에 반영한다. 문법을 바꾸는 플래그와 HTML 출력을 바꾸는
 * 플래그는 따로 모은다. */
static int
cmdline_callback(int opt, char const* value, void* data)
{
    (void) data;   /* 사용하지 않는 콜백 인자 */

    switch(opt) {
        case 0:
            if(input_path) {
                fprintf(stderr, "Too many arguments. Only one input file can be specified.\n");
                fprintf(stderr, "Use --help for more info.\n");
                exit(EXIT_FAILURE);
            }
            input_path = value;
            break;

        case 'o':   output_path = value; break;
        case 'f':   want_fullhtml = 1; break;
        case 'x':   want_xhtml = 1; renderer_flags |= MD_HTML_FLAG_XHTML; break;
        case 's':   want_stat = 1; break;
        case 'r':   want_replay_fuzz = 1; break;
        case 'h':   usage(); exit(EXIT_SUCCESS); break;
        case 'v':   version(); exit(EXIT_SUCCESS); break;

        case '1':   html_title = value; break;
        case '2':   css_path = value; break;

        case 'c':   parser_flags |= MD_DIALECT_COMMONMARK; break;
        case 'g':   parser_flags |= MD_DIALECT_GITHUB; break;

        case 'D':   parser_flags |= MD_FLAG_ADMONITIONS; break;
        case 'E':   renderer_flags |= MD_HTML_FLAG_VERBATIM_ENTITIES; break;
        case 'M':   parser_flags |= MD_FLAG_HIGHLIGHT; break;
        case 'C':   parser_flags |= MD_FLAG_INSERT; break;
        case 'A':   parser_flags |= MD_FLAG_PERMISSIVEATXHEADERS; break;
        case 'I':   parser_flags |= MD_FLAG_NOINDENTEDCODEBLOCKS; break;
        case 'F':   parser_flags |= MD_FLAG_NOHTMLBLOCKS; break;
        case 'G':   parser_flags |= MD_FLAG_NOHTMLSPANS; break;
        case 'H':   parser_flags |= MD_FLAG_NOHTML; break;
        case 'W':   parser_flags |= MD_FLAG_COLLAPSEWHITESPACE; break;
        case 'U':   parser_flags |= MD_FLAG_PERMISSIVEURLAUTOLINKS; break;
        case '.':   parser_flags |= MD_FLAG_PERMISSIVEWWWAUTOLINKS; break;
        case '@':   parser_flags |= MD_FLAG_PERMISSIVEEMAILAUTOLINKS; break;
        case 'V':   parser_flags |= MD_FLAG_PERMISSIVEAUTOLINKS; break;
        case 'T':   parser_flags |= MD_FLAG_TABLES; break;
        case 'P':   parser_flags |= MD_FLAG_SPOILERS; break;
        case 'S':   parser_flags |= MD_FLAG_STRIKETHROUGH; break;
        case '^':   parser_flags |= MD_FLAG_SUPERSCRIPTS; break;
        case '~':   parser_flags |= MD_FLAG_SUBSCRIPTS; break;
        case 'L':   parser_flags |= MD_FLAG_LATEXMATHSPANS; break;
        case 'K':   parser_flags |= MD_FLAG_WIKILINKS; break;
        case 'X':   parser_flags |= MD_FLAG_TASKLISTS; break;
        case '_':   parser_flags |= MD_FLAG_UNDERLINE; break;
        case 'N':   parser_flags |= MD_FLAG_FOOTNOTES; break;
        case 'B':   parser_flags |= MD_FLAG_HARD_SOFT_BREAKS; break;
        case 'Y':   parser_flags |= MD_FLAG_PRESERVEBLANKLINES; break;

        default:
            fprintf(stderr, "Illegal option: %s\n", value);
            fprintf(stderr, "Use --help for more info.\n");
            exit(EXIT_FAILURE);
            break;
    }

    return 0;
}

/* 옵션을 읽고 파일을 연 뒤 변환 결과를 종료 상태로 돌려준다. */
int
main(int argc, char** argv)
{
    FILE* in = stdin;
    FILE* out = stdout;
    int ret = 0;

    if(cmdline_read(cmdline_options, argc, argv, cmdline_callback, NULL) != 0) {
        usage();
        exit(EXIT_FAILURE);
    }

    /* 경로를 생략하거나 '-'를 지정한 쪽은 표준 스트림을 그대로 사용한다. */
    if(input_path != NULL && strcmp(input_path, "-") != 0) {
        in = fopen(input_path, "rb");
        if(in == NULL) {
            fprintf(stderr, "Cannot open %s.\n", input_path);
            exit(EXIT_FAILURE);
        }
    }
    if(output_path != NULL && strcmp(output_path, "-") != 0) {
        out = fopen(output_path, "wt");
        if(out == NULL) {
            fprintf(stderr, "Cannot open %s.\n", output_path);
            exit(EXIT_FAILURE);
        }
    }

    ret = process_file((input_path != NULL) ? input_path : "<stdin>", in, out);
    /* 이 함수에서 별도로 연 파일만 닫는다. */
    if(in != stdin)
        fclose(in);
    if(out != stdout)
        fclose(out);

    return ret;
}
