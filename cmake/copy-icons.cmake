# Copies the dock icons fetched by scripts/fetch-icons.sh into the bundle, if present.
# Usage: cmake -DSRC=<assets/icons> -DDST=<bundle Resources/icons> -P copy-icons.cmake
if(EXISTS "${SRC}")
    file(GLOB icons "${SRC}/*.svg" "${SRC}/*.png")
    file(MAKE_DIRECTORY "${DST}")
    file(COPY ${icons} DESTINATION "${DST}")
endif()
