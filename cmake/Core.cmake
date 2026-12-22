add_library(ide_json src/core/preview/jsondocument.cpp)
target_compile_features(ide_json PUBLIC cxx_std_20)
target_include_directories(ide_json PUBLIC src/core/preview)
target_link_libraries(ide_json PUBLIC Qt6::Core)

add_library(ide_review src/core/review/ChangeTree.cpp)
target_compile_features(ide_review PUBLIC cxx_std_20)
target_include_directories(ide_review PUBLIC src/core)

add_library(ide_tasks INTERFACE)
target_include_directories(ide_tasks INTERFACE src/core/application)
target_link_libraries(ide_tasks INTERFACE Qt6::Concurrent ide_process)

add_library(ide_process
  src/core/execution/processsupervisor.cpp
  src/core/execution/processgroup.cpp
  src/core/execution/processrunner.cpp)
target_compile_features(ide_process PUBLIC cxx_std_20)
target_include_directories(ide_process PUBLIC src/core/execution)
target_link_libraries(ide_process PUBLIC Qt6::Core)

add_library(ide_changelists src/core/changelists/changelists.cpp)
set_target_properties(ide_changelists PROPERTIES AUTOMOC ON)
target_compile_features(ide_changelists PUBLIC cxx_std_20)
target_include_directories(ide_changelists PUBLIC src/core/changelists)
target_link_libraries(ide_changelists PUBLIC Qt6::Core)

add_library(ide_git_core
  src/core/git/blame.cpp
  src/core/git/graphmodel.cpp
  src/core/git/historyactions.cpp
  src/core/git/gitprocess.cpp
  src/core/git/commitmodel.cpp
  src/core/git/commitguard.cpp
  src/core/git/logmodel.cpp
  src/core/git/pushmodel.cpp)
target_compile_features(ide_git_core PUBLIC cxx_std_20)
target_include_directories(ide_git_core PUBLIC src/core/git)
target_link_libraries(ide_git_core PUBLIC ide_process Qt6::Core)

add_library(ide_extension_state INTERFACE)
target_include_directories(ide_extension_state INTERFACE src/core/extensions)
target_link_libraries(ide_extension_state INTERFACE Qt6::Core)

add_library(ide_navigation
  src/core/navigation/lspclient.cpp
  src/core/navigation/navigation.cpp
  src/core/navigation/webservice.cpp
  src/core/navigation/webaliases.cpp)
target_compile_features(ide_navigation PUBLIC cxx_std_20)
target_include_directories(ide_navigation PUBLIC src/core/navigation)
target_link_libraries(ide_navigation PUBLIC ide_process ide_languages Qt6::Core)

add_library(ide_extensions src/core/extensions/pluginregistry.cpp)
target_compile_features(ide_extensions PUBLIC cxx_std_20)
target_include_directories(ide_extensions PUBLIC src/core/extensions)
target_link_libraries(ide_extensions PUBLIC ide_process ide_extension_state Qt6::Core)

add_library(ide_languages
  src/core/languages/languageregistry.cpp
  src/core/languages/syntaxgrammar.cpp)
target_compile_features(ide_languages PUBLIC cxx_std_20)
target_include_directories(ide_languages PUBLIC src/core/languages)
target_link_libraries(ide_languages PUBLIC ide_extension_state Qt6::Core)
qt_add_resources(ide_languages builtin_languages PREFIX "/languages" BASE examples/languages/vue
  FILES examples/languages/vue/language.json examples/languages/vue/vue.tmLanguage.json
        examples/languages/vue/javascript.tmLanguage.json examples/languages/vue/css.tmLanguage.json)

add_library(ide_history src/core/history/historyrepository.cpp)
target_compile_features(ide_history PUBLIC cxx_std_20)
target_include_directories(ide_history PUBLIC src/core/history)
target_link_libraries(ide_history PUBLIC Qt6::Core PRIVATE SQLite3::SQLite3)

add_library(ide_documents src/core/documents/documentservice.cpp src/core/documents/filecopy.cpp)
target_compile_features(ide_documents PUBLIC cxx_std_20)
target_include_directories(ide_documents PUBLIC src/core/documents)
target_link_libraries(ide_documents PUBLIC Qt6::Core)

add_library(ide_comparison
  src/core/review/comparison.cpp
  src/core/review/selectionhistory.cpp)
target_compile_features(ide_comparison PUBLIC cxx_std_20)
target_include_directories(ide_comparison PUBLIC src/core/review)
target_link_libraries(ide_comparison PUBLIC ide_git_core Qt6::Core)

add_library(ide_workspace src/core/workspace/workspace.cpp)
target_compile_features(ide_workspace PUBLIC cxx_std_20)
target_include_directories(ide_workspace PUBLIC src/core/workspace)
target_link_libraries(ide_workspace PUBLIC ide_history ide_git_core Qt6::Core)

add_library(ide_launch
  src/core/launch/launchtypes.cpp
  src/core/launch/launchregistry.cpp
  src/core/launch/npmdiscovery.cpp
  src/core/launch/scriptdiscovery.cpp
  src/core/launch/configstore.cpp)
target_compile_features(ide_launch PUBLIC cxx_std_20)
target_include_directories(ide_launch PUBLIC src/core/launch)
target_link_libraries(ide_launch PUBLIC ide_process Qt6::Core)

add_library(ide_file_tree src/core/review/filehierarchy.cpp)
target_compile_features(ide_file_tree PUBLIC cxx_std_20)
target_include_directories(ide_file_tree PUBLIC src/core/review)
target_link_libraries(ide_file_tree PUBLIC Qt6::Core)

add_library(ide_terminal src/core/terminal/ptysession.cpp)
set_target_properties(ide_terminal PROPERTIES AUTOMOC ON)
target_compile_features(ide_terminal PUBLIC cxx_std_20)
target_include_directories(ide_terminal PUBLIC src/core/terminal)
target_link_libraries(ide_terminal PUBLIC ide_process Qt6::Core)
if(UNIX AND NOT APPLE)
  target_link_libraries(ide_terminal PRIVATE util)
endif()
