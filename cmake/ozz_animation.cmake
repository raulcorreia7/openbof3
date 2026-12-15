# ozz-animation (MIT), optional skeletal animation backend behind engine::anim (falls back to built-in TRS/SLERP).

option(ENABLE_OZZ "Enable ozz-animation skeletal animation backend when installed" ON)

if(ENABLE_OZZ)
	find_package(ozz_animation QUIET)
	if(TARGET ozz_animation::ozz_animation)
		set(ENGINE_OZZ_FOUND TRUE)
	else()
		set(ENGINE_OZZ_FOUND FALSE)
	endif()
else()
	set(ENGINE_OZZ_FOUND FALSE)
endif()
