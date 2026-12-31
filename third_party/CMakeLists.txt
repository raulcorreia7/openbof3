# Game-runtime third-party targets (included only by games/bof3/runtime/CMakeLists.txt).
# Engine, hosts, and SDK targets never include this file.
include_guard(GLOBAL)

set(_tp_root "${CMAKE_CURRENT_LIST_DIR}")

# ---------------------------------------------------------------------------
# minicoro (MIT-0 OR Unlicense, header-only)
# ---------------------------------------------------------------------------
set(ENGINE_MINICORO_SOURCE_DIR "" CACHE PATH "Offline local override directory for minicoro.h")
if(NOT TARGET minicoro)
	if(ENGINE_MINICORO_SOURCE_DIR)
		set(_minicoro_dir "${ENGINE_MINICORO_SOURCE_DIR}")
	else()
		set(_minicoro_dir "${_tp_root}/minicoro")
	endif()
	if(NOT EXISTS "${_minicoro_dir}/minicoro.h")
		message(FATAL_ERROR "minicoro.h not found under '${_minicoro_dir}' (offline-first build; no network fetch)")
	endif()
	add_library(minicoro INTERFACE)
	target_include_directories(minicoro SYSTEM INTERFACE $<BUILD_INTERFACE:${_minicoro_dir}>)
endif()

# ---------------------------------------------------------------------------
# sha1 (Public Domain, header-only)
# ---------------------------------------------------------------------------
set(ENGINE_SHA1_SOURCE_DIR "" CACHE PATH "Offline local override directory for sha1.hpp")
if(NOT TARGET sha1)
	if(ENGINE_SHA1_SOURCE_DIR)
		set(_sha1_dir "${ENGINE_SHA1_SOURCE_DIR}")
	else()
		set(_sha1_dir "${_tp_root}/sha1")
	endif()
	if(NOT EXISTS "${_sha1_dir}/sha1.hpp")
		message(FATAL_ERROR "sha1.hpp not found under '${_sha1_dir}' (offline-first build; no network fetch)")
	endif()
	add_library(sha1 INTERFACE)
	target_include_directories(sha1 SYSTEM INTERFACE $<BUILD_INTERFACE:${_sha1_dir}>)
endif()

# ---------------------------------------------------------------------------
# PsyZ (read-only submodule, linked only by games/bof3/runtime and bridge)
# ---------------------------------------------------------------------------
set(BOF3_PSYZ_DIR "" CACHE PATH "Path to a psyz checkout (defaults to third_party/psyz)")
if(BOF3_PSYZ_DIR)
	set(_psyz_checkout "${BOF3_PSYZ_DIR}")
elseif(EXISTS "${_tp_root}/psyz/psyz/include/psyz.h")
	set(_psyz_checkout "${_tp_root}/psyz")
elseif(EXISTS "${_tp_root}/../../bof3/enhanced/third_party/psyz/psyz/include/psyz.h")
	set(_psyz_checkout "${_tp_root}/../../bof3/enhanced/third_party/psyz")
else()
	set(_psyz_checkout "${_tp_root}/psyz")
endif()
get_filename_component(_psyz_checkout "${_psyz_checkout}" ABSOLUTE)
set(PSYZ_ROOT "${_psyz_checkout}/psyz")

if(EXISTS "${PSYZ_ROOT}/include/psyz.h" AND NOT TARGET psyz_headers)
	add_library(psyz_headers INTERFACE)
	target_include_directories(psyz_headers SYSTEM INTERFACE $<BUILD_INTERFACE:${PSYZ_ROOT}/include>)
	target_compile_definitions(psyz_headers INTERFACE __psyz)
	add_library(psx_backend_headers ALIAS psyz_headers)
endif()

set(_psyz_runtime_dir "${PROJECT_SOURCE_DIR}/games/bof3/runtime/compat")
set(_psyz_libsnd_c "${_psyz_runtime_dir}/spu/libsnd.c")
set(_psyz_renames_h "${_psyz_runtime_dir}/kernel/psyz_renames.h")

if(EXISTS "${PSYZ_ROOT}/src/platform/psyz.c" AND EXISTS "${_psyz_libsnd_c}" AND EXISTS "${_psyz_renames_h}" AND NOT TARGET psyz)
	set(PSYZ_SOURCES
		"${PSYZ_ROOT}/src/platform/psyz.c"
		"${PSYZ_ROOT}/src/psyz/dma.c"
		"${PSYZ_ROOT}/src/psyz/libapi.c"
		"${PSYZ_ROOT}/src/psyz/libetc.c"
		"${_psyz_checkout}/decomp/src/libcard/card.c"
		"${_psyz_checkout}/decomp/src/libcard/init.c"
		"${_psyz_checkout}/decomp/src/libgte/geo_03.c"
		"${_psyz_checkout}/decomp/src/libgte/msc02.c"
		"${_psyz_checkout}/decomp/src/libgte/sqrtbl.c"
		"${_psyz_checkout}/decomp/src/libgte/ratan.c"
		"${PSYZ_ROOT}/src/psyz/libgte.c"
		"${_psyz_checkout}/decomp/src/libcd/c_002.c"
		"${_psyz_checkout}/decomp/src/libcd/c_003.c"
		"${_psyz_checkout}/decomp/src/libcd/c_005.c"
		"${_psyz_checkout}/decomp/src/libcd/c_007.c"
		"${_psyz_checkout}/decomp/src/libcd/c_008.c"
		"${_psyz_checkout}/decomp/src/libcd/c_009.c"
		"${_psyz_checkout}/decomp/src/libcd/c_010.c"
		"${_psyz_checkout}/decomp/src/libcd/cdrom.c"
		"${_psyz_checkout}/decomp/src/libcd/sys.c"
		"${_psyz_checkout}/decomp/src/libspu/s_cb.c"
		"${_psyz_checkout}/decomp/src/libspu/s_crwa.c"
		"${_psyz_checkout}/decomp/src/libspu/s_dcb.c"
		"${_psyz_checkout}/decomp/src/libspu/s_f.c"
		"${_psyz_checkout}/decomp/src/libspu/s_gks.c"
		"${_psyz_checkout}/decomp/src/libspu/s_grmp.c"
		"${_psyz_checkout}/decomp/src/libspu/s_gtm.c"
		"${_psyz_checkout}/decomp/src/libspu/s_gva.c"
		"${_psyz_checkout}/decomp/src/libspu/s_gvv.c"
		"${_psyz_checkout}/decomp/src/libspu/s_i.c"
		"${_psyz_checkout}/decomp/src/libspu/s_ih.c"
		"${_psyz_checkout}/decomp/src/libspu/s_ini.c"
		"${_psyz_checkout}/decomp/src/libspu/s_it.c"
		"${_psyz_checkout}/decomp/src/libspu/s_itc.c"
		"${_psyz_checkout}/decomp/src/libspu/s_m.c"
		"${_psyz_checkout}/decomp/src/libspu/s_m_f.c"
		"${_psyz_checkout}/decomp/src/libspu/s_m_init.c"
		"${_psyz_checkout}/decomp/src/libspu/s_m_int.c"
		"${_psyz_checkout}/decomp/src/libspu/s_m_m.c"
		"${_psyz_checkout}/decomp/src/libspu/s_m_util.c"
		"${_psyz_checkout}/decomp/src/libspu/s_m_wsa.c"
		"${_psyz_checkout}/decomp/src/libspu/s_n2p.c"
		"${_psyz_checkout}/decomp/src/libspu/s_q.c"
		"${_psyz_checkout}/decomp/src/libspu/s_r.c"
		"${_psyz_checkout}/decomp/src/libspu/s_rmp.c"
		"${_psyz_checkout}/decomp/src/libspu/s_sav.c"
		"${_psyz_checkout}/decomp/src/libspu/s_sca.c"
		"${_psyz_checkout}/decomp/src/libspu/s_si.c"
		"${_psyz_checkout}/decomp/src/libspu/s_sia.c"
		"${_psyz_checkout}/decomp/src/libspu/s_sic.c"
		"${_psyz_checkout}/decomp/src/libspu/s_sk.c"
		"${_psyz_checkout}/decomp/src/libspu/s_snc.c"
		"${_psyz_checkout}/decomp/src/libspu/s_snv.c"
		"${_psyz_checkout}/decomp/src/libspu/s_splv.c"
		"${_psyz_checkout}/decomp/src/libspu/s_sr.c"
		"${_psyz_checkout}/decomp/src/libspu/s_sra.c"
		"${_psyz_checkout}/decomp/src/libspu/s_srd.c"
		"${_psyz_checkout}/decomp/src/libspu/s_srmp.c"
		"${_psyz_checkout}/decomp/src/libspu/s_srv.c"
		"${_psyz_checkout}/decomp/src/libspu/s_stc.c"
		"${_psyz_checkout}/decomp/src/libspu/s_stm.c"
		"${_psyz_checkout}/decomp/src/libspu/s_stsa.c"
		"${_psyz_checkout}/decomp/src/libspu/s_sva.c"
		"${_psyz_checkout}/decomp/src/libspu/s_svara.c"
		"${_psyz_checkout}/decomp/src/libspu/s_svdr.c"
		"${_psyz_checkout}/decomp/src/libspu/s_svlsa.c"
		"${_psyz_checkout}/decomp/src/libspu/s_svp.c"
		"${_psyz_checkout}/decomp/src/libspu/s_svrra.c"
		"${_psyz_checkout}/decomp/src/libspu/s_svsa.c"
		"${_psyz_checkout}/decomp/src/libspu/s_svsl.c"
		"${_psyz_checkout}/decomp/src/libspu/s_svsra.c"
		"${_psyz_checkout}/decomp/src/libspu/s_svv.c"
		"${_psyz_checkout}/decomp/src/libspu/s_w.c"
		"${_psyz_checkout}/decomp/src/libspu/s_wp.c"
		"${_psyz_checkout}/decomp/src/libspu/spu.c"
		"${_psyz_checkout}/decomp/src/libspu/sr_gaks.c"
		"${_psyz_checkout}/decomp/src/libspu/sr_sv.c"
		"${PSYZ_ROOT}/src/psyz/libspu.c"
		"${_psyz_checkout}/decomp/src/libsnd/cres.c"
		"${_psyz_checkout}/decomp/src/libsnd/miditime.c"
		"${_psyz_checkout}/decomp/src/libsnd/pause.c"
		"${_psyz_checkout}/decomp/src/libsnd/play.c"
		"${_psyz_checkout}/decomp/src/libsnd/playmode.c"
		"${_psyz_checkout}/decomp/src/libsnd/replay.c"
		"${_psyz_checkout}/decomp/src/libsnd/sepinit.c"
		"${_psyz_checkout}/decomp/src/libsnd/seqinit.c"
		"${_psyz_checkout}/decomp/src/libsnd/sscall.c"
		"${_psyz_checkout}/decomp/src/libsnd/ssclose.c"
		"${_psyz_checkout}/decomp/src/libsnd/sscres.c"
		"${_psyz_checkout}/decomp/src/libsnd/ssend.c"
		"${_psyz_checkout}/decomp/src/libsnd/ssinit.c"
		"${_psyz_checkout}/decomp/src/libsnd/ssinit_c.c"
		"${_psyz_checkout}/decomp/src/libsnd/ssinit_h.c"
		"${_psyz_checkout}/decomp/src/libsnd/ssloop.c"
		"${_psyz_checkout}/decomp/src/libsnd/ssopenpj.c"
		"${_psyz_checkout}/decomp/src/libsnd/ssopenqj.c"
		"${_psyz_checkout}/decomp/src/libsnd/ssplay.c"
		"${_psyz_checkout}/decomp/src/libsnd/ssquit.c"
		"${_psyz_checkout}/decomp/src/libsnd/sssattr.c"
		"${_psyz_checkout}/decomp/src/libsnd/sssmv.c"
		"${_psyz_checkout}/decomp/src/libsnd/ssstart.c"
		"${_psyz_checkout}/decomp/src/libsnd/sssv.c"
		"${_psyz_checkout}/decomp/src/libsnd/ssvol.c"
		"${_psyz_checkout}/decomp/src/libsnd/sstable.c"
		"${_psyz_checkout}/decomp/src/libsnd/sstick.c"
		"${_psyz_checkout}/decomp/src/libsnd/sstickcb.c"
		"${_psyz_checkout}/decomp/src/libsnd/ut_ako.c"
		"${_psyz_checkout}/decomp/src/libsnd/ut_autop.c"
		"${_psyz_checkout}/decomp/src/libsnd/ut_cadsr.c"
		"${_psyz_checkout}/decomp/src/libsnd/ut_gpa.c"
		"${_psyz_checkout}/decomp/src/libsnd/ut_gva.c"
		"${_psyz_checkout}/decomp/src/libsnd/ut_key.c"
		"${_psyz_checkout}/decomp/src/libsnd/ut_keyv.c"
		"${_psyz_checkout}/decomp/src/libsnd/ut_rdel.c"
		"${_psyz_checkout}/decomp/src/libsnd/ut_rdep.c"
		"${_psyz_checkout}/decomp/src/libsnd/ut_rev.c"
		"${_psyz_checkout}/decomp/src/libsnd/ut_roff.c"
		"${_psyz_checkout}/decomp/src/libsnd/ut_ron.c"
		"${_psyz_checkout}/decomp/src/libsnd/ut_vvol.c"
		"${_psyz_checkout}/decomp/src/libsnd/vol.c"
		"${_psyz_checkout}/decomp/src/libsnd/vm_aloc1.c"
		"${_psyz_checkout}/decomp/src/libsnd/vm_aloc2.c"
		"${_psyz_checkout}/decomp/src/libsnd/vm_autop.c"
		"${_psyz_checkout}/decomp/src/libsnd/vm_doff.c"
		"${_psyz_checkout}/decomp/src/libsnd/vm_f.c"
		"${_psyz_checkout}/decomp/src/libsnd/vm_g.c"
		"${_psyz_checkout}/decomp/src/libsnd/vm_init.c"
		"${_psyz_checkout}/decomp/src/libsnd/vm_noff.c"
		"${_psyz_checkout}/decomp/src/libsnd/vm_nowof.c"
		"${_psyz_checkout}/decomp/src/libsnd/vm_nowon.c"
		"${_psyz_checkout}/decomp/src/libsnd/vm_vsu.c"
		"${_psyz_checkout}/decomp/src/libsnd/vs_mono.c"
		"${_psyz_checkout}/decomp/src/libsnd/vs_srv.c"
		"${_psyz_checkout}/decomp/src/libsnd/vs_vab.c"
		"${_psyz_checkout}/decomp/src/libsnd/vs_vh.c"
		"${_psyz_checkout}/decomp/src/libsnd/vs_vtb.c"
		"${_psyz_checkout}/decomp/src/libsnd/vs_vtc.c"
		"${_psyz_checkout}/decomp/src/libc2/rand.c"
		"${_psyz_checkout}/decomp/src/libpress/libpress.c"
		"${PSYZ_ROOT}/src/psyz/mdec.c"
		"${PSYZ_ROOT}/src/psyz/vlc.c"
		"${_psyz_libsnd_c}"
		"${PSYZ_ROOT}/src/psyz/libgte_sw_sqrt.c"
	)

	# libspu's DMA path passes the logical byte count instead of a DMA block count.
	set_source_files_properties(
		"${_psyz_checkout}/decomp/src/libspu/spu.c"
		PROPERTIES COMPILE_DEFINITIONS "Psyz_SpuMemWrite=Psyz_SpuDmaWrite"
	)

	add_library(psyz STATIC ${PSYZ_SOURCES})
	set_target_properties(psyz PROPERTIES
		C_STANDARD 11
		C_STANDARD_REQUIRED ON
		C_EXTENSIONS ON
		POSITION_INDEPENDENT_CODE ON
		UNITY_BUILD OFF
	)
	target_compile_definitions(psyz PUBLIC __psyz PRIVATE _FILE_OFFSET_BITS=64)
	target_include_directories(psyz SYSTEM PUBLIC $<BUILD_INTERFACE:${PSYZ_ROOT}/include>)
	target_include_directories(psyz SYSTEM PRIVATE
		"${_psyz_checkout}/decomp/src/libsnd"
		"${PSYZ_ROOT}/src/psyz"
	)
	target_include_directories(psyz PRIVATE
		"${PROJECT_SOURCE_DIR}"
		"${PROJECT_SOURCE_DIR}/games/bof3/runtime"
	)
	if(MSVC)
		target_compile_options(psyz PRIVATE /W0 "/FI${_psyz_renames_h}")
	else()
		target_compile_options(psyz PRIVATE -w
			"SHELL:-include \"${_psyz_renames_h}\""
			"-fmacro-prefix-map=${_psyz_checkout}/="
		)
	endif()
	add_library(psx_backend ALIAS psyz)
endif()
