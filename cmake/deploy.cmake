# Appele par POST_BUILD : cmake -DDLL= -DINFO= -DDEPLOY_DIR= -P deploy.cmake
file(MAKE_DIRECTORY "${DEPLOY_DIR}/bin")

# Protection contre le verrouillage de la DLL
execute_process(COMMAND tasklist /FI "IMAGENAME eq mm.exe" /NH
                OUTPUT_VARIABLE _tl ERROR_QUIET)
set(_running FALSE)
if(_tl MATCHES "mm\\.exe")
  set(_running TRUE)
endif()

# info.json est toujours copie (non verrouille)
file(COPY "${INFO}" DESTINATION "${DEPLOY_DIR}")
message(STATUS "info.json deploye -> ${DEPLOY_DIR}")

if(_running)
  message(WARNING "mm.exe est en cours d'execution : la DLL est verrouillee. "
                  "Copie de la DLL IGNOREE. Fermez le jeu puis recompilez.")
else()
  file(COPY "${DLL}" DESTINATION "${DEPLOY_DIR}/bin")
  message(STATUS "DLL deployee -> ${DEPLOY_DIR}/bin")
endif()
