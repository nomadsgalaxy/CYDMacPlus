cmake_minimum_required(VERSION 3.9)
project(NowPlaying C)
add_application(NowPlaying
    NowPlaying.c
    Resources.r
    TYPE "APPL"
    CREATOR "TMnp"
)
# Small code for a 128K Mac.
set_target_properties(NowPlaying PROPERTIES COMPILE_OPTIONS -Os)
