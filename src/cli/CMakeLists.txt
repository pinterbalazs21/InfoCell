add_library(cli-lib STATIC
    App.cc
    App.h
    CellCommands.cc
    CellCommands.h
    CellGraphCommands.cc
    CellGraphCommands.h
    LoopCommands.cc
    LoopCommands.h
    LoopCompose.cc
    LoopCompose.h
    LoopCorrespondence.cc
    LoopCorrespondence.h
    LoopInduction.cc
    LoopInduction.h
    LoopDimensions.cc
    LoopDimensions.h
    LoopEmerge.cc
    LoopEmerge.h
    LoopFeatures.cc
    LoopFeatures.h
    LoopObjects.cc
    LoopObjects.h
    LoopRelational.cc
    LoopRelational.h
    LoopScript.cc
    LoopScript.h
    SolverCommands.cc
    SolverCommands.h
)

target_link_libraries(cli-lib
PUBLIC
    CLI11::CLI11
    arc-lib
    cells-lib
    config
    grammar-lib
)

target_include_directories(cli-lib
PUBLIC
    ${HEADER_ROOT_DIR}
)

add_executable(infocell-cli
    main.cc
)

target_link_libraries(infocell-cli
PRIVATE
    cli-lib
)
