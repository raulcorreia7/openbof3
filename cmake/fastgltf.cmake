# fastgltf (MIT), optional preferred glTF 2.0 backend behind engine::media (falls back to cgltf when absent).

option(ENABLE_FASTGLTF "Enable fastgltf glTF 2.0 backend when installed (falls back to cgltf)" ON)

if(ENABLE_FASTGLTF)
	find_package(fastgltf QUIET)
	if(TARGET fastgltf::fastgltf)
		set(ENGINE_FASTGLTF_FOUND TRUE)
	else()
		set(ENGINE_FASTGLTF_FOUND FALSE)
	endif()
else()
	set(ENGINE_FASTGLTF_FOUND FALSE)
endif()
