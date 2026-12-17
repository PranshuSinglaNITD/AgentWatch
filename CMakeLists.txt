cmake_minimum_required(VERSION 3.20)
project(AgentWatch LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_executable(agentwatch
    src/main.cpp
    src/process_monitor.cpp
    src/dir_watcher.cpp
)
target_include_directories(agentwatch PRIVATE include)
add_executable(stress_agent
    tests/stress_agent.cpp
)
if(WIN32)
    target_link_libraries(agentwatch PRIVATE psapi kernel32)
    target_link_libraries(stress_agent PRIVATE kernel32)
endif()