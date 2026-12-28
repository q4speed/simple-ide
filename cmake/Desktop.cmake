add_library(ide_layout
  src/desktop/layout/layoutstate.cpp
  src/desktop/layout/editorareafocus.cpp)
target_compile_features(ide_layout PUBLIC cxx_std_20)
target_include_directories(ide_layout PUBLIC src/desktop)
target_link_libraries(ide_layout PUBLIC Qt6::Widgets)

add_library(ide_json_ui
  src/desktop/preview/jsontab.cpp
  src/desktop/preview/jsonpreview.cpp
  src/desktop/preview/jsoncomparison.cpp)
target_compile_features(ide_json_ui PUBLIC cxx_std_20)
target_include_directories(ide_json_ui PUBLIC src/desktop)
target_link_libraries(ide_json_ui PUBLIC ide_json ide_layout ide_tasks Qt6::Widgets)

add_library(ide_editor
  src/desktop/editor/changeoverview.cpp
  src/desktop/editor/editorpresentation.cpp
  src/desktop/editor/editor.cpp
  src/desktop/editor/editorcomment.cpp
  src/desktop/preview/previewhost.cpp
  src/desktop/preview/openapipreview.cpp
  src/desktop/preview/svgpreview.cpp
  src/desktop/editor/markdownpreview.cpp
  src/desktop/editor/markdowncode.cpp
  src/desktop/editor/syntaxlexer.cpp
  src/desktop/editor/rungutter.cpp)
target_compile_features(ide_editor PUBLIC cxx_std_20)
target_include_directories(ide_editor PUBLIC src/desktop ${QSCI_INCLUDE})
target_link_libraries(ide_editor PUBLIC ide_launch ide_tasks ide_comparison ide_languages ide_layout Qt6::Widgets Qt6::Concurrent ${QSCI_LIBRARY} PRIVATE Qt6::Svg)

add_library(ide_projects
  src/desktop/project/projectmenu.cpp
  src/desktop/project/projecthost.cpp)
target_compile_features(ide_projects PUBLIC cxx_std_20)
target_include_directories(ide_projects PUBLIC src/desktop)
target_link_libraries(ide_projects PUBLIC Qt6::Widgets)

add_library(ide_messages src/desktop/common/systemmessages.cpp)
target_compile_features(ide_messages PUBLIC cxx_std_20)
target_include_directories(ide_messages PUBLIC src/desktop)
target_link_libraries(ide_messages PUBLIC ide_layout Qt6::Widgets)

add_library(ide_file_tree_ui src/desktop/git/changedfilesview.cpp)
set_target_properties(ide_file_tree_ui PROPERTIES AUTOMOC ON)
target_compile_features(ide_file_tree_ui PUBLIC cxx_std_20)
target_include_directories(ide_file_tree_ui PUBLIC src/desktop)
target_link_libraries(ide_file_tree_ui PUBLIC ide_file_tree ide_tasks Qt6::Widgets)

add_library(ide_workbench src/desktop/settings/workbench.cpp)
target_compile_features(ide_workbench PUBLIC cxx_std_20)
target_include_directories(ide_workbench PUBLIC src/desktop)
target_link_libraries(ide_workbench PUBLIC Qt6::Widgets)
qt_add_resources(ide_workbench ui_resources PREFIX "/icons" BASE resources/icons
  FILES
    resources/icons/actions/branch.svg
    resources/icons/actions/clear.svg
    resources/icons/actions/collapse-all.svg
    resources/icons/actions/commit-message.svg
    resources/icons/actions/continue.svg
    resources/icons/actions/debug.svg
    resources/icons/actions/expand-all.svg
    resources/icons/actions/files.svg
    resources/icons/actions/history.svg
    resources/icons/actions/json.svg
    resources/icons/actions/locate-file.svg
    resources/icons/actions/new-session.svg
    resources/icons/actions/preview.svg
    resources/icons/actions/refresh.svg
    resources/icons/actions/run.svg
    resources/icons/actions/settings.svg
    resources/icons/actions/source.svg
    resources/icons/actions/split.svg
    resources/icons/actions/step-over.svg
    resources/icons/actions/stop.svg
    resources/icons/actions/terminal.svg
    resources/icons/controls/chevron-down.svg
    resources/icons/controls/chevron-up.svg
    resources/icons/controls/minimize.svg
    resources/icons/files/vue.svg)
if(APPLE)
  find_library(CARBON_FRAMEWORK Carbon REQUIRED)
  find_library(APPLICATION_SERVICES_FRAMEWORK ApplicationServices REQUIRED)
  target_link_libraries(ide_workbench PRIVATE ${CARBON_FRAMEWORK} ${APPLICATION_SERVICES_FRAMEWORK})
endif()

add_library(ide_git_ui
  src/desktop/git/gitsettings.cpp
  src/desktop/git/localchangespanel.cpp
  src/desktop/git/gitlogpanel.cpp
  src/desktop/git/gitui.cpp
  src/desktop/git/gitactions.cpp
  src/desktop/git/branchmenu.cpp
  src/desktop/git/gitadddialog.cpp
  src/desktop/git/gitgraphdelegate.cpp
  src/desktop/git/gitlogactions.cpp
  src/desktop/git/commitdialog.cpp
  src/desktop/git/gitconflicts.cpp
  src/desktop/git/clonedialog.cpp
  src/desktop/git/pushdialog.cpp)
target_compile_features(ide_git_ui PUBLIC cxx_std_20)
target_include_directories(ide_git_ui PUBLIC src/desktop)
target_link_libraries(ide_git_ui PUBLIC ide_workbench ide_file_tree_ui ide_editor ide_messages ide_git_core ide_changelists Qt6::Widgets Qt6::Concurrent)

add_library(ide_terminal_ui src/desktop/terminal/terminalview.cpp)
set_target_properties(ide_terminal_ui PROPERTIES AUTOMOC ON)
target_compile_features(ide_terminal_ui PUBLIC cxx_std_20)
target_include_directories(ide_terminal_ui PUBLIC src/desktop)
target_link_libraries(ide_terminal_ui PUBLIC ide_terminal Qt6::Widgets PRIVATE ide_vterm)

add_library(ide_image_preview src/desktop/editor/imagepreview.cpp)
target_compile_features(ide_image_preview PUBLIC cxx_std_20)
target_include_directories(ide_image_preview PUBLIC src/desktop)
target_link_libraries(ide_image_preview PUBLIC ide_layout Qt6::Widgets)

add_library(ide_project_ui
  src/desktop/navigation/codenavigation.cpp
  src/desktop/settings/navigationsettings.cpp
  src/desktop/run/runcontroller.cpp
  src/desktop/run/runconfigurationdialog.cpp
  src/desktop/project/projectwindow_construction.cpp
  src/desktop/project/projectwindow_documents.cpp
  src/desktop/project/blamegutter.cpp
  src/desktop/project/projectwindow_editorgit.cpp
  src/desktop/project/projectfiletree.cpp
  src/desktop/project/projectwindow_workspace.cpp
  src/desktop/project/projectwindow_filehistory.cpp
  src/desktop/project/projectwindow_fileoperations.cpp
  src/desktop/project/projectwindow_extensions.cpp
  src/desktop/settings/extensionmanager.cpp
  src/desktop/project/searchpanel.cpp
  src/desktop/run/debugsession.cpp
  src/desktop/console/console.cpp
  src/desktop/console/console_git.cpp
  src/desktop/console/console_terminal.cpp
  src/desktop/terminal/terminalshells.cpp
  src/desktop/console/logview.cpp)
target_compile_features(ide_project_ui PUBLIC cxx_std_20)
target_link_libraries(ide_project_ui PUBLIC ide_json_ui ide_image_preview ide_navigation ide_terminal_ui ide_git_ui ide_projects ide_process ide_extensions ide_documents ide_workspace Qt6::Network)
