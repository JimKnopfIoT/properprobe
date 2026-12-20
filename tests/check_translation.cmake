# SPDX-FileCopyrightText: 2026 JimKnopfIoT
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Fails if a text in the source has no translation. Works on a copy.
get_filename_component(name "${TS}" NAME)
file(COPY "${TS}" DESTINATION "${WORK}")
execute_process(COMMAND "${LUPDATE}" -no-obsolete -locations none "${SOURCES}" -ts "${WORK}/${name}"
  RESULT_VARIABLE result OUTPUT_QUIET)
if(NOT result EQUAL 0)
  message(FATAL_ERROR "lupdate failed")
endif()
file(READ "${WORK}/${name}" text)
string(REPLACE ";" "," text "${text}")
string(REGEX MATCHALL "<source>[^<]*</source>[ \n]*<translation type=\"unfinished\"" missing "${text}")
if(missing)
  message(FATAL_ERROR "not translated: ${missing}")
endif()
if(text MATCHES "unfinished")
  message(FATAL_ERROR "unfinished translation")
endif()
