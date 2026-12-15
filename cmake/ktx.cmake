# KTX-Software (Apache-2.0), optional KTX2 texture backend behind engine::media (falls back to built-in KTX2 reader).

option(ENABLE_KTX "Enable KTX-Software KTX2 backend when installed" ON)

if(ENABLE_KTX)
	find_package(Ktx QUIET)
	if(TARGET KTX::ktx)
		set(ENGINE_KTX_FOUND TRUE)
	else()
		set(ENGINE_KTX_FOUND FALSE)
	endif()
else()
	set(ENGINE_KTX_FOUND FALSE)
endif()
