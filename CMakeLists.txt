cmake_minimum_required(VERSION 3.14)

# ESP-IDF는 컴포넌트 안에서 project() 호출을 지원하지 않는다. 먼저 ESP-IDF에 포함된 빌드인지
# 확인해 소스와 헤더만 등록한다.
# so we need to check if we're building as part of an ESP-IDF 
# project or standalone.
if(IDF_TARGET)
    idf_component_register(
        SRC_DIRS "src"
        INCLUDE_DIRS "src"
    )
endif()

if(NOT IDF_TARGET)
    project(MD4C
        VERSION "0.6.0"
        HOMEPAGE_URL "https://github.com/mity/md4c"
        LANGUAGES C
    )

    # 일부 임베디드 도구는 CMake 설정 전에 패키지 정보를 읽는다. 그래서 미리 만든 파일도
    # 저장소에 두고 템플릿으로 생성한 결과와 대조한다. 값이 다르면 빌드 디렉터리의 .expected
    # 파일을 검토해 버전과 구성을 맞춘다.
    # CMake's configure time. Hence we have them directly in the repo, but lets
    # at least check, they're up to date.
    #
    # If not, after a review of the generated one in the build dir need to be
    # committed as replacement of the respective pre-generated one. Unless we
    # do some really significant change like directory restructuring or introduce
    # some lib dependencies, it should be just about keeping the version in sync
    # between these files.
    configure_file(idf_component.yml.in    idf_component.yml.expected    @ONLY)
    configure_file(library.json.in         library.json.expected         @ONLY)
    configure_file(library.properties.in   library.properties.expected   @ONLY)

    # 운영체제마다 다른 줄 끝 문자는 무시하되 그 밖의 내용이 다르면 설정을 중단한다.
    function(CheckPregeneratedFile rel_path)
        execute_process(
            COMMAND ${CMAKE_COMMAND} -E compare_files --ignore-eol
            ${CMAKE_CURRENT_SOURCE_DIR}/${rel_path}
            ${CMAKE_CURRENT_BINARY_DIR}/${rel_path}.expected
            RESULT_VARIABLE compare_result
        )
        if(NOT compare_result EQUAL 0)
            message(FATAL_ERROR "The pre-generated ${rel_path} file is not up to date.")
        endif()
    endfunction()

    CheckPregeneratedFile(idf_component.yml)
    CheckPregeneratedFile(library.json)
    CheckPregeneratedFile(library.properties)

    # 플랫폼과 상위 프로젝트 유무에 따라 빌드 옵션의 기본값을 고른다.
    set(BUILD_SHARED_LIBS_default ON)
    set(BUILD_HTML_LIBRARY_default ON)
    set(BUILDMD2HTML_EXECUTABLE_default ON)
    if(WIN32)
        # Windows에서는 라이브러리를 설치할 표준 경로가 없어 기본으로 정적 라이브러리를
        # 만든다.
        # rather by default build static lib.
        set(BUILD_SHARED_LIBS_default OFF)
    endif()
    if(NOT PROJECT_IS_TOP_LEVEL)
        # 다른 프로젝트가 MD4C를 포함한 경우 기본으로 라이브러리만 빌드한다.
        # project only needs the libs.
        set(BUILDMD2HTML_EXECUTABLE_default OFF)
    endif()

    # 아래 옵션으로 각 기본값을 따로 바꿀 수 있다.
    option(
        BUILD_SHARED_LIBS
        "Build using shared libraries"
        ${BUILD_SHARED_LIBS_default}
    )
    option(
        BUILD_HTML_LIBRARY
        "Whether to compile the libmd-html library"
        ${BUILD_HTML_LIBRARY_default}
    )
    option(
        BUILD_MD2HTML_EXECUTABLE
        "Whether to compile the md2html command line tool (requires libmd-html)"
        ${BUILDMD2HTML_EXECUTABLE_default}
    )

    # 명령행 도구가 HTML 렌더러에 의존하므로 함께 빌드할 수 있는 조합인지 검사한다.
    if(BUILD_MD2HTML_EXECUTABLE AND NOT BUILD_HTML_LIBRARY)
        message(FATAL_ERROR "BUILD_MD2HTML_EXECUTABLE requires BUILD_HTML_LIBRARY=ON")
    endif()


    set(CMAKE_CONFIGURATION_TYPES Debug Release RelWithDebInfo MinSizeRel)
    # 명시한 빌드 유형이 없으면 환경 변수를 살피고, 거기에도 없으면 Release를 쓴다.
    if(NOT CMAKE_BUILD_TYPE)
        set(CMAKE_BUILD_TYPE $ENV{CMAKE_BUILD_TYPE})

        if(NOT CMAKE_BUILD_TYPE)
            set(CMAKE_BUILD_TYPE "Release")
        endif()
    endif()

    if(CMAKE_C_COMPILER_ID MATCHES GNU|Clang)
        add_compile_options(-Wall -Wextra -Wshadow)

        # Qt에서 사용하는 Integrity 컴파일러는 블록 중간의 변수 선언을 처리하지 못한다. GCC와
        # Clang에서도 이 패턴을 경고하게 한다.
        # build MD4C with Integrity compiler which chokes whenever a declaration
        # is not at the beginning of a block.
        add_compile_options(-Wdeclaration-after-statement)
    elseif(MSVC)
        # MSVC가 표준 C 라이브러리 함수에 내는 보안 관련 경고를 끈다.
        add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
        add_compile_options(/W3)

        # 기존 런타임 옵션을 제거한 뒤 디버그와 릴리스에 맞는 정적 C 런타임을 지정한다.
        string(REGEX REPLACE "/M[DT]d?" "" CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG}")
        string(REGEX REPLACE "/M[DT]d?" "" CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS_RELEASE}")
        string(REGEX REPLACE "/M[DT]d?" "" CMAKE_C_FLAGS_RELWITHDEBINFO "{$CMAKE_C_FLAGS_RELWITHDEBINFO}")
        string(REGEX REPLACE "/M[DT]d?" "" CMAKE_C_FLAGS_MINSIZEREL "${CMAKE_C_FLAGS_MINSIZEREL}")
        set(CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG} /MTd")
        set(CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS_RELEASE} /MT")
        set(CMAKE_C_FLAGS_RELWITHDEBINFO "${CMAKE_C_FLAGS_RELEASE} /MT")
        set(CMAKE_C_FLAGS_MINSIZEREL "${CMAKE_C_FLAGS_RELEASE} /MT")
    endif()

    include(GNUInstallDirs)

    add_subdirectory(src)
    add_subdirectory(md2html)
endif()
