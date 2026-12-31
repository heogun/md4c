
# 명령행 변환 도구 md2html을 빌드하고 실행 파일과 매뉴얼을 설치한다.
if(BUILD_MD2HTML_EXECUTABLE)
    add_executable(md2html cmdline.c cmdline.h md2html.c)
    target_link_libraries(md2html PRIVATE md4c-html)
    # 버전 표시가 프로젝트 설정과 일치하도록 세 부분의 버전 번호를 컴파일할 때 전달한다.
    target_compile_definitions(md2html PRIVATE
        MD_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
        MD_VERSION_MINOR=${PROJECT_VERSION_MINOR}
        MD_VERSION_RELEASE=${PROJECT_VERSION_PATCH}
    )

    # macOS에서 공유 라이브러리를 쓸 때는 실행 파일 위치를 뜻하는 @loader_path를 기준으로
    # 설치된 라이브러리를 찾도록 런타임 검색 경로를 지정한다.
    if(APPLE AND BUILD_SHARED_LIBS)
        set_target_properties(md2html PROPERTIES
            INSTALL_RPATH "@loader_path/../${CMAKE_INSTALL_LIBDIR}"
        )
    endif()

    install(
        TARGETS md2html
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    )
    install(FILES "md2html.1" DESTINATION "${CMAKE_INSTALL_MANDIR}/man1")
endif()
