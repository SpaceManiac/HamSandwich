file(GLOB_RECURSE sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
HamSandwich_add_executable(
	absurdarea
	SOURCES ${sources}
)
target_compile_definitions(absurdarea PRIVATE DIRECTORS)
target_link_libraries(absurdarea steam_api)

install(FILES "LICENSE.txt" RENAME "LICENSE.AbsurdArea.txt" TYPE BIN COMPONENT absurdarea/executables)
