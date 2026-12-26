#pragma once
/**
 * @file    export.hpp
 * @module  Boost.ABI
 * @purpose Platform bağımsız DLL dışa/içe aktarma (dllexport/dllimport)
 *          makrolarını tek merkezden tanımlar.
 */

#if defined(_WIN32) || defined(__CYGWIN__)
  #if defined(BOOST_CORE_EXPORTS)
    #define BOOST_CORE_API __declspec(dllexport)
  #else
    #define BOOST_CORE_API __declspec(dllimport)
  #endif
  #if defined(BOOST_PACKS_EXPORTS)
    #define BOOST_PACKS_API __declspec(dllexport)
  #else
    #define BOOST_PACKS_API __declspec(dllimport)
  #endif
#elif defined(__GNUC__) || defined(__clang__)
  #define BOOST_CORE_API  __attribute__((visibility("default")))
  #define BOOST_PACKS_API __attribute__((visibility("default")))
#else
  #define BOOST_CORE_API
  #define BOOST_PACKS_API
#endif
