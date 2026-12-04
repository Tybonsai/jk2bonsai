# Copies files from more than one folder into one, for a package whose zip command runs in a single
# folder (assets/CMakeLists.txt: assetsmv.pk3 holds the assets and the root's CHANGELOG.md).
#
#   cmake -DDST=<folder> -DLIST=<list file> -P StageFiles.cmake
#
# The list file holds "<from>|<to>" entries separated by semicolons: an absolute file, and its path
# under DST. DST is emptied first, so a file taken off the list leaves the package.

if(NOT DST OR NOT LIST)
	message(FATAL_ERROR "StageFiles.cmake needs -DDST=<folder> -DLIST=<list file>")
endif()

file(READ "${LIST}" entries)
file(REMOVE_RECURSE "${DST}")
foreach(entry IN LISTS entries)
	string(FIND "${entry}" "|" bar)
	if(bar LESS 0)
		continue()
	endif()
	string(SUBSTRING "${entry}" 0 ${bar} from)
	math(EXPR bar "${bar} + 1")
	string(SUBSTRING "${entry}" ${bar} -1 to)
	configure_file("${from}" "${DST}/${to}" COPYONLY)
endforeach()
