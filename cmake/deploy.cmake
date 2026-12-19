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

# DXVK livre avec le mod (le mod le copie lui-meme a cote de mm.exe)
file(COPY "${CMAKE_CURRENT_LIST_DIR}/../deps/dxvk" DESTINATION "${DEPLOY_DIR}")
message(STATUS "DXVK deploye -> ${DEPLOY_DIR}/dxvk")

# Icones des commandes
file(GLOB _icons "${CMAKE_CURRENT_LIST_DIR}/../assets/icons/*.png")
list(FILTER _icons EXCLUDE REGEX "(apercu|_medaillon)")
file(COPY ${_icons} DESTINATION "${DEPLOY_DIR}/icons")
message(STATUS "Icones deployees -> ${DEPLOY_DIR}/icons")
