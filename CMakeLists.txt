cmake_minimum_required(VERSION 3.10)
project(MemoryManager CXX)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(memory_manager main.cpp MemoryAllocator.cpp)
