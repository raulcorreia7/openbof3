add_library(engine_sim SHARED
	src/world.cpp
	src/hierarchy.cpp
	src/relations.cpp
	src/reflection.cpp
	src/prefab.cpp
	src/events.cpp
	src/scheduler.cpp
	src/snapshot.cpp
)
add_library(engine::sim ALIAS engine_sim)
target_compile_features(engine_sim PUBLIC cxx_std_23)
target_sources(engine_sim PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/sim/components.hpp
		include/engine/sim/world.hpp
		include/engine/sim/hierarchy.hpp
		include/engine/sim/relations.hpp
		include/engine/sim/reflection.hpp
		include/engine/sim/prefab.hpp
		include/engine/sim/events.hpp
		include/engine/sim/scheduler.hpp
		include/engine/sim/snapshot.hpp
)
target_compile_definitions(engine_sim
	PUBLIC
		ENTT_ID_TYPE=std::uint64_t
	PRIVATE
		ENTT_API_EXPORT
	INTERFACE
		ENTT_API_IMPORT
)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
	target_compile_options(engine_sim PRIVATE -fno-gnu-unique)
endif()
target_link_libraries(engine_sim
	PUBLIC
		engine::core
		EnTT::EnTT
	PRIVATE
		openbof3::warnings
)

if(BUILD_TESTING)
	function(engine_sim_test name source)
		add_executable(engine_sim_${name}_test ${source})
		target_link_libraries(engine_sim_${name}_test PRIVATE engine::sim openbof3::warnings)
		add_test(NAME engine_sim_${name} COMMAND engine_sim_${name}_test)
	endfunction()

	engine_sim_test(ecs_benchmark tests/ecs_benchmark.cpp)
	engine_sim_test(hierarchy_relations_prefab tests/hierarchy_relations_prefab.cpp)
	engine_sim_test(reflection_snapshot tests/reflection_snapshot.cpp)
	engine_sim_test(events_scheduler tests/events_scheduler.cpp)
endif()
