# Make sure the user is not executing this script directly
if(NOT InMV)
	message(FATAL_ERROR "Use the top-level cmake script!")
endif(NOT InMV)

set(AssetsFiles
	"fonts/anewhope.fontdat"
	"fonts/anewhope_sharp1.fontdat"
	"fonts/anewhope_sharp1.tga"
	"fonts/anewhope_sharp2.fontdat"
	"fonts/anewhope_sharp2.tga"
	"fonts/anewhope_sharp3.fontdat"
	"fonts/anewhope_sharp3.tga"
	"fonts/anewhope_sharp4.fontdat"
	"fonts/anewhope_sharp4.tga"
	"fonts/anewhope_sharp5.fontdat"
	"fonts/anewhope_sharp5.tga"
	"fonts/anewhope.tga"
	"fonts/ergoec_sharp1.fontdat"
	"fonts/ergoec_sharp1.tga"
	"fonts/ergoec_sharp2.fontdat"
	"fonts/ergoec_sharp2.tga"
	"fonts/ergoec_sharp3.fontdat"
	"fonts/ergoec_sharp3.tga"
	"fonts/ergoec_sharp4.fontdat"
	"fonts/ergoec_sharp4.tga"
	"fonts/ergoec_sharp5.fontdat"
	"fonts/ergoec_sharp5.tga"
	"fonts/ocr_a.fontdat"
	"fonts/ocr_a_sharp1.fontdat"
	"fonts/ocr_a_sharp1.tga"
	"fonts/ocr_a_sharp2.fontdat"
	"fonts/ocr_a_sharp2.tga"
	"fonts/ocr_a_sharp3.fontdat"
	"fonts/ocr_a_sharp3.tga"
	"fonts/ocr_a_sharp4.fontdat"
	"fonts/ocr_a_sharp4.tga"
	"fonts/ocr_a.tga"

	"gfx/2d/code_new_roman_mip1.tga"
	"gfx/2d/code_new_roman_mip2.tga"
	"gfx/2d/code_new_roman_mip3.tga"
	"gfx/2d/code_new_roman.tga"
	"gfx/2d/demorec.tga"
	"gfx/2d/mplus_1m_bold_mip1.tga"
	"gfx/2d/mplus_1m_bold_mip2.tga"
	"gfx/2d/mplus_1m_bold_mip3.tga"
	"gfx/2d/mplus_1m_bold.tga"
	"gfx/emoji/100.tga"
	"gfx/emoji/LICENSE.txt"
	"gfx/emoji/alien.tga"
	"gfx/emoji/angry.tga"
	"gfx/emoji/blush.tga"
	"gfx/emoji/boom.tga"
	"gfx/emoji/broken_heart.tga"
	"gfx/emoji/clap.tga"
	"gfx/emoji/crown.tga"
	"gfx/emoji/cry.tga"
	"gfx/emoji/eyes.tga"
	"gfx/emoji/fire.tga"
	"gfx/emoji/ghost.tga"
	"gfx/emoji/grin.tga"
	"gfx/emoji/heart.tga"
	"gfx/emoji/heart_eyes.tga"
	"gfx/emoji/joy.tga"
	"gfx/emoji/muscle.tga"
	"gfx/emoji/neutral.tga"
	"gfx/emoji/ok.tga"
	"gfx/emoji/poop.tga"
	"gfx/emoji/pray.tga"
	"gfx/emoji/rage.tga"
	"gfx/emoji/robot.tga"
	"gfx/emoji/rofl.tga"
	"gfx/emoji/rolleyes.tga"
	"gfx/emoji/sad.tga"
	"gfx/emoji/salute.tga"
	"gfx/emoji/scream.tga"
	"gfx/emoji/skull.tga"
	"gfx/emoji/sleeping.tga"
	"gfx/emoji/smile.tga"
	"gfx/emoji/smirk.tga"
	"gfx/emoji/sob.tga"
	"gfx/emoji/sparkles.tga"
	"gfx/emoji/star.tga"
	"gfx/emoji/sunglasses.tga"
	"gfx/emoji/sweat_smile.tga"
	"gfx/emoji/thinking.tga"
	"gfx/emoji/thumbsdown.tga"
	"gfx/emoji/thumbsup.tga"
	"gfx/emoji/tongue.tga"
	"gfx/emoji/trophy.tga"
	"gfx/emoji/upside_down.tga"
	"gfx/emoji/wave.tga"
	"gfx/emoji/wink.tga"
	"gfx/emoji/wow.tga"
	"gfx/emoji/zzz.tga"
	"gfx/menus/srv_102.jpg"
	"gfx/menus/srv_103.jpg"
	"gfx/menus/srv_104.jpg"

	"shaders/jk2mv.shader_mv"
	"shaders/sabers.dynGlow"

	"strip/mv.sp"

	"ui/jk2mpingame.txt"
	"ui/jk2mp/controls.menu_patch"
	"ui/jk2mp/createserver.menu_patch"
	"ui/jk2mp/ingame_controls.menu_patch"
	"ui/jk2mp/ingame_player.menu_patch"
	"ui/jk2mp/ingame_setup.menu_patch"
	"ui/jk2mp/ingame_setup_modoptions.menu"
	"ui/jk2mp/joinserver.menu_patch"
	"ui/jk2mp/setup.menu_patch"
	"ui/jk2mv/download_info.menu"
	"ui/jk2mv/download_popup.menu"
	"ui/jk2mv/update_popup.menu"
	"ui/jk2mv/report_popup.menu"
	"ui/jk2mv/bugreport_popup.menu"
	"ui/jk2mv/changelog_popup.menu"
	"ui/jk2mv/settings.txt"

	"vm/cgame_102.map"
	"vm/cgame_103.map"
	"vm/cgame_104.map"
	"vm/jk2mpgame_102.map"
	"vm/jk2mpgame_103.map"
	"vm/jk2mpgame_104.map"
	"vm/ui_102.map"
	"vm/ui_103.map"
	"vm/ui_104.map"
)

source_group("assetsmv" FILES ${AssetsFiles})

# generate assetsmv.pk3
if(MultiConfigGenerator)
	set(OUTFILE ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/base/assetsmv.pk3)
else()
	set(OUTFILE ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/base/assetsmv.pk3)
endif()

# The package holds the assets and the root's CHANGELOG.md, as ui/jk2mv/changelog.txt (What's New,
# src/client/cl_update.cpp). The zip command runs in one folder, so both are copied into one first.
set(AssetsStage "${CMAKE_CURRENT_BINARY_DIR}/assetsmv_stage")
set(AssetsStageList "")
foreach(f IN LISTS AssetsFiles)
	list(APPEND AssetsStageList "${CMAKE_CURRENT_SOURCE_DIR}/${f}|${f}")
endforeach()
list(APPEND AssetsStageList "${CMAKE_SOURCE_DIR}/CHANGELOG.md|ui/jk2mv/changelog.txt")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/assetsmv_stage.txt" "${AssetsStageList}")
add_custom_command(OUTPUT "${AssetsStage}/ui/jk2mv/changelog.txt"
	COMMAND ${CMAKE_COMMAND} "-DDST=${AssetsStage}" "-DLIST=${CMAKE_CURRENT_BINARY_DIR}/assetsmv_stage.txt"
		-P "${CMAKE_SOURCE_DIR}/tools/StageFiles.cmake"
	DEPENDS ${AssetsFiles} "${CMAKE_SOURCE_DIR}/CHANGELOG.md" "${CMAKE_SOURCE_DIR}/tools/StageFiles.cmake"
		"${CMAKE_CURRENT_BINARY_DIR}/assetsmv_stage.txt"
)

include(InstallZIP)
add_zip_command(${CMAKE_CURRENT_BINARY_DIR}/assetsmv.pk3 ${OUTFILE}
	DIR "${AssetsStage}"
	FILES "${AssetsFiles};ui/jk2mv/changelog.txt"
	DEPENDS "${AssetsStage}/ui/jk2mv/changelog.txt"
)

add_custom_target(assetsmv DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/assetsmv.pk3" ${AssetsFiles})

if(WIN32 OR BuildPortableVersion)
	install(FILES ${CMAKE_CURRENT_BINARY_DIR}/assetsmv.pk3 DESTINATION "base")
elseif(APPLE)
	install(FILES ${CMAKE_CURRENT_BINARY_DIR}/assetsmv.pk3 DESTINATION "jk2bonsai.app/Contents/MacOS/base")
else()
	install(FILES ${CMAKE_CURRENT_BINARY_DIR}/assetsmv.pk3 DESTINATION "share/jk2bonsai/base")
endif()
