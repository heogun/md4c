set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS 1)

# 헤더나 라이브러리 설치 경로를 절대 경로로 지정했다면 앞에 설치 접두어를 중복해서 붙이지
# 않는다.
include(JoinPaths.cmake) # CMake 3.20부터는 cmake_path(APPEND)도 쓸 수 있다.
join_paths(PKGCONFIG_INCLUDEDIR "\${prefix}" "${CMAKE_INSTALL_INCLUDEDIR}")
join_paths(PKGCONFIG_LIBDIR "\${prefix}" "${CMAKE_INSTALL_LIBDIR}")

# 마크다운 파서 라이브러리와 pkg-config 파일을 만들고 설치한다.
configure_file(md4c.pc.in md4c.pc @ONLY)
add_library(md4c md4c.c md4c.h)
# 빌드 중에는 소스 트리의 헤더를, 설치한 뒤에는 설치 경로의 공개 헤더를 참조한다.
target_include_directories(md4c PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
)
target_compile_definitions(md4c PRIVATE "$<$<CONFIG:Debug>:DEBUG>")
set_target_properties(md4c PROPERTIES
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR}
    PUBLIC_HEADER md4c.h
)
install(
    TARGETS md4c
    EXPORT md4cConfig
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    PUBLIC_HEADER DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/md4c.pc DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)

# HTML 출력이 필요할 때만 렌더러와 엔티티 표를 별도 라이브러리로 묶는다.
if(BUILD_HTML_LIBRARY)
    configure_file(md4c-html.pc.in md4c-html.pc @ONLY)
    add_library(md4c-html md4c-html.c md4c-html.h entity.c entity.h)
    target_include_directories(md4c-html PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
    )
    set_target_properties(md4c-html PROPERTIES
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR}
        PUBLIC_HEADER md4c-html.h
    )
    # 렌더러를 사용하는 프로젝트가 파서도 함께 연결하도록 의존성을 공개한다.
    target_link_libraries(md4c-html PUBLIC md4c)
    install(
        TARGETS md4c-html
        EXPORT md4cConfig
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        PUBLIC_HEADER DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    )
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/md4c-html.pc DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
endif()

# 다른 CMake 프로젝트가 md4c:: 이름으로 설치된 대상을 참조할 수 있게 내보낸다.
install(EXPORT md4cConfig DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/md4c/ NAMESPACE md4c::)
