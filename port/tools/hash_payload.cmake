# cmake -DOUT=<file> -DF101=<path> ... -DF107=<path> -DF112=<path> [-DF109=<path>] [-DF110=<path>] -P hash_payload.cmake
# The installer's checksum list (payload_ids.h IDR_PAYLOAD_SHA256): one "<resource id> <sha256>" line per embedded file,
# so the installer can tell a damaged download (or a file damaged on its way to the disk) from a good one.
# 109 (SDL3.dll), 110 (discord_partner_sdk.dll) and 113 (the fighter importer) are in the installer only in some builds: hashed when given.
# -DEXTRA=<id>,<id>,...: more resources (the lounge's level files, ids from 300), each with its -DF<id>=<path>.
set(lines "")
set(extra "")
if(DEFINED EXTRA AND NOT "${EXTRA}" STREQUAL "")
    string(REPLACE "," ";" extra "${EXTRA}")
endif()
foreach(id 101 102 103 104 105 106 107 109 110 112 113 ${extra})
    if((id EQUAL 109 OR id EQUAL 110 OR id EQUAL 113) AND (NOT DEFINED F${id} OR "${F${id}}" STREQUAL ""))
        continue()
    endif()
    if(NOT DEFINED F${id} OR NOT EXISTS "${F${id}}")
        message(FATAL_ERROR "hash_payload: no file for resource ${id}")
    endif()
    file(SHA256 "${F${id}}" h)
    string(APPEND lines "${id} ${h}\n")
endforeach()
file(WRITE "${OUT}" "${lines}")
