cmake_minimum_required(VERSION 3.22)
project(LyraReaderDesktop VERSION 0.0.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 6.7 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 Concurrent ShaderTools Widgets PrintSupport)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Qt6DBus 6.7 QUIET)
endif()
find_package(Threads REQUIRED)
find_package(Qt6Keychain 0.14 REQUIRED)
find_package(ICU REQUIRED COMPONENTS i18n uc)
get_filename_component(LYRA_READER_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(LYRA_READER_RUST_PROFILE "debug" CACHE STRING "Rust build profile (debug or release)")
if(WIN32)
    set(RUST_LIBRARY_NAME lyra_reader_desktop_ffi.lib)
else()
    set(RUST_LIBRARY_NAME liblyra_reader_desktop_ffi.a)
endif()
set(LYRA_READER_RUST_LIBRARY "${LYRA_READER_ROOT}/target/${LYRA_READER_RUST_PROFILE}/${RUST_LIBRARY_NAME}" CACHE FILEPATH "Built Rust desktop static library")
add_library(lyra_reader_rust STATIC IMPORTED GLOBAL)
set_target_properties(lyra_reader_rust PROPERTIES IMPORTED_LOCATION "${LYRA_READER_RUST_LIBRARY}")
find_program(LYRA_CARGO_EXECUTABLE cargo REQUIRED)
set(LYRA_CARGO_PROFILE_ARGS)
if(LYRA_READER_RUST_PROFILE STREQUAL "release")
    list(APPEND LYRA_CARGO_PROFILE_ARGS --release)
elseif(NOT LYRA_READER_RUST_PROFILE STREQUAL "debug")
    message(FATAL_ERROR "LYRA_READER_RUST_PROFILE must be debug or release")
endif()
add_custom_target(lyra_reader_build
    COMMAND ${CMAKE_COMMAND} -E env "CARGO_TARGET_DIR=${LYRA_READER_ROOT}/target"
        ${LYRA_CARGO_EXECUTABLE} build --locked -p lyra-reader-desktop-ffi ${LYRA_CARGO_PROFILE_ARGS}
    WORKING_DIRECTORY "${LYRA_READER_ROOT}"
    BYPRODUCTS "${LYRA_READER_RUST_LIBRARY}"
    COMMENT "Checking/building the Rust document service"
    VERBATIM)
add_dependencies(lyra_reader_rust lyra_reader_build)

# Compile against tracked headers independently; Rust is needed only at final link.
add_library(lyrareader_platform INTERFACE)
target_include_directories(lyrareader_platform INTERFACE src)
target_link_libraries(lyrareader_platform INTERFACE ICU::i18n ICU::uc
    Qt6::Quick Qt6::QuickControls2 Qt6::Concurrent Qt6::Widgets Qt6::PrintSupport
    Qt6Keychain::Qt6Keychain Threads::Threads)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND TARGET Qt6::DBus)
    target_link_libraries(lyrareader_platform INTERFACE Qt6::DBus)
    target_compile_definitions(lyrareader_platform INTERFACE LYRA_READER_FILE_MANAGER_DBUS)
endif()
target_link_libraries(lyra_reader_rust INTERFACE Threads::Threads ${CMAKE_DL_LIBS})
if(WIN32)
    target_link_libraries(lyra_reader_rust INTERFACE userenv ws2_32 bcrypt ntdll)
elseif(UNIX AND NOT APPLE)
    target_link_libraries(lyra_reader_rust INTERFACE m rt util)
endif()
add_library(lyrareader_shell STATIC src/ReadingScrollMemory.cpp src/ReadingScrollMemory.h src/ReadingMarkdown.cpp src/ReadingMarkdown.h src/ReadingSourceHighlight.cpp src/ReadingSourceHighlight.h src/ReadingTextGeometry.cpp src/ReadingTextGeometry.h src/WheelPolicy.cpp src/WheelPolicy.h src/QuitCoordinator.cpp src/QuitCoordinator.h src/SignatureArtwork.cpp src/SignatureArtwork.h src/DisplayCalibration.cpp src/DisplayCalibration.h src/AuxiliaryWindowPolicy.cpp src/AuxiliaryWindowPolicy.h src/ReaderController.cpp src/ReaderController.h src/ReaderAi.cpp src/ReaderSummary.cpp src/ReaderSummaryBatch.cpp src/ReaderTranslation.cpp src/ReaderPassages.cpp src/ReaderSelection.cpp src/SelectionGrabber.h src/PageItem.cpp src/PageItem.h src/CropItem.cpp src/CropItem.h src/WorkspaceController.cpp src/WorkspaceController.h src/CredentialStore.cpp src/CredentialStore.h src/AnnotationOverlay.cpp src/AnnotationOverlay.h src/PaperAppearance.cpp src/PaperAppearance.h src/PdfPrintJob.cpp src/PdfPrintJob.h src/RasterCache.cpp src/RasterCache.h src/RasterJobs.cpp src/RasterJobs.h src/RenderBudget.cpp src/RenderBudget.h src/BudgetedTexture.cpp src/BudgetedTexture.h src/NativeRaster.cpp src/NativeRaster.h src/PreviewController.cpp src/PreviewController.h)
target_sources(lyrareader_shell PRIVATE src/AnnotationPassageText.cpp src/AnnotationPassageText.h)
target_sources(lyrareader_shell PRIVATE src/OutlineSidebarModel.cpp src/OutlineSidebarModel.h)
target_sources(lyrareader_shell PRIVATE src/ReadingPerformance.cpp src/ReadingPerformance.h)
target_sources(lyrareader_shell PRIVATE src/ReadingTargets.cpp src/ReadingTargets.h)
target_sources(lyrareader_shell PRIVATE src/ChatGptAccounts.cpp src/ChatGptAccounts.h)
target_sources(lyrareader_shell PRIVATE src/ReadingTermController.cpp src/ReadingTermController.h)
target_sources(lyrareader_shell PRIVATE src/ContentDragItem.cpp src/ContentDragItem.h
    src/ReaderWindowFactory.cpp src/ReaderWindowFactory.h src/LocalFileIdentity.cpp src/LocalFileIdentity.h)
target_sources(lyrareader_shell PRIVATE src/RenderTrace.cpp src/RenderTrace.h)
target_sources(lyrareader_shell PRIVATE src/RecentCoverCache.cpp src/RecentCoverCache.h)
target_sources(lyrareader_shell PRIVATE src/WindowGeometryActivity.cpp src/WindowGeometryActivity.h)
target_sources(lyrareader_shell PRIVATE src/ReaderDocumentReading.cpp src/ReaderRegionPersistence.cpp)
target_sources(lyrareader_shell PRIVATE src/FileDialogNavigation.cpp src/FileDialogNavigation.h)
target_sources(lyrareader_shell PRIVATE src/DateFormatting.cpp src/DateFormatting.h src/AuditController.cpp src/AuditController.h src/NavigationController.cpp src/NavigationController.h)
target_sources(lyrareader_shell PRIVATE src/ConnectionTestController.cpp src/ConnectionTestController.h)
target_link_libraries(lyrareader_shell PUBLIC lyrareader_platform)
find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
set(LYRA_READER_APP_ICON_SOURCE "${LYRA_READER_ROOT}/apps/macos/Support/AppIcon.icns")
set(LYRA_READER_APP_ICON_SCRIPT "${LYRA_READER_ROOT}/scripts/extract-app-icon.py")
set(LYRA_READER_APP_ICON_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/application-icons")
# Generate from the macOS source of truth, including when only its bytes change.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${LYRA_READER_APP_ICON_SOURCE}" "${LYRA_READER_APP_ICON_SCRIPT}")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${LYRA_READER_APP_ICON_SCRIPT}"
    "${LYRA_READER_APP_ICON_SOURCE}" "${LYRA_READER_APP_ICON_DIRECTORY}"
    RESULT_VARIABLE LYRA_READER_ICON_RESULT)
if(NOT LYRA_READER_ICON_RESULT EQUAL 0)
    message(FATAL_ERROR "Could not extract the production macOS application icon")
endif()
set(LYRA_READER_APP_ICON_FILES)
foreach(ICON_SIZE 16 32 64 128 256 512 1024)
    set(ICON_PNG "${LYRA_READER_APP_ICON_DIRECTORY}/${ICON_SIZE}.png")
    set_source_files_properties("${ICON_PNG}" PROPERTIES QT_RESOURCE_ALIAS "application-icons/${ICON_SIZE}.png")
    list(APPEND LYRA_READER_APP_ICON_FILES "${ICON_PNG}")
endforeach()
add_library(lyrareader_main_objects OBJECT src/main.cpp src/ApplicationIcon.cpp)
target_link_libraries(lyrareader_main_objects PRIVATE lyrareader_platform)
qt_add_executable(LyraReader $<TARGET_OBJECTS:lyrareader_main_objects>)
qt_add_resources(LyraReader application_icon PREFIX "/" FILES ${LYRA_READER_APP_ICON_FILES})
target_link_libraries(LyraReader PRIVATE lyrareader_shell lyra_reader_rust)
set(LYRA_READER_QML_FILES qml/NoteBadge.qml qml/ContentResizeHandles.qml qml/Main.qml qml/ReaderPane.qml qml/ReaderPageHud.qml qml/FocusModeOverlay.qml qml/LyraReaderTheme.qml qml/LyraToolButton.qml qml/LyraCheckBox.qml qml/SecondaryToolStrip.qml qml/DocumentReading.qml qml/AiPrereadingWorkflow.qml qml/AiSummaryWorkflow.qml
    qml/PlacedTextEditing.qml qml/PlacedTextLayer.qml qml/AnnotationNotePaper.qml qml/ContentTextLayer.qml qml/PaperRegion.qml qml/PaperStaticRegion.qml qml/PaperTearEdges.qml qml/TranslationLayer.qml qml/ExportTools.qml qml/AiRegionCard.qml qml/RegionPaperSurface.qml qml/RegionNotes.qml qml/AuditDialog.qml qml/AuditClearConfirmation.qml qml/AuditTrailContent.qml qml/SettingsStylePreview.qml
    qml/SettingsWindow.qml qml/AiTaskReviewWindow.qml qml/PdfPreviewWindow.qml qml/ReaderChrome.qml qml/ReaderViewOptions.qml qml/SecondaryTools.qml qml/FillSignTools.qml qml/FillSignInspector.qml qml/TypedSignatureDialog.qml qml/DrawnSignatureDialog.qml qml/SignaturePad.qml qml/ContentEditing.qml qml/ContentInspector.qml qml/ContentPageLayer.qml qml/ContentAlignmentGuides.qml qml/WelcomeView.qml qml/ReaderSidebar.qml qml/OutlineSidebar.qml qml/AnnotationSidebar.js qml/DocumentCanvas.qml qml/DocumentSelectionPointer.qml qml/PageTextView.qml qml/PageInteraction.qml
    qml/PageOverview.qml qml/OverviewTools.qml qml/PageExports.qml qml/RedactionReview.qml qml/RedactionLayer.qml qml/FormOverlay.qml qml/DocumentDraftBar.qml qml/PreviewPanel.qml qml/PreviewPageLink.qml qml/AnnotationsLayer.qml qml/AnnotationHandles.qml qml/AnnotationTools.qml qml/SearchPanel.qml qml/AiPanel.qml qml/AiSummaryTask.qml qml/AiTranslationLanguagePicker.qml qml/AiTranslationTask.qml qml/AiTranslationRow.qml qml/TranslationInlinePreview.qml qml/AiSelectionExcerpt.qml qml/SummaryCatalog.qml qml/SummaryBatchResults.qml qml/AiResult.qml qml/AiMarkdownBlocks.qml qml/AiCodeBlock.qml qml/AiHorizontalReadingView.qml qml/AiTableBlock.qml qml/AiSummarySections.qml qml/SummaryPresentation.js qml/AiConversation.qml qml/AiChatHistory.qml qml/AiHistoryWorkspace.qml qml/AiReadingNotes.qml qml/AiReadingNotesContent.qml qml/AiReadingThoughts.qml qml/AiReadingDisclosure.qml qml/ReadingNotesSidebar.qml qml/AiTaskStore.qml qml/AiTaskHistory.qml qml/AiReadingScrollView.qml qml/AiReadingScrollBar.qml qml/ReaderDialogs.qml qml/FileReductionDialog.qml qml/QuitDialog.qml qml/ReaderLogic.js)
file(GLOB LYRA_READER_ICONS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/icons/*.svg")
list(APPEND LYRA_READER_QML_FILES qml/AiTermPopup.qml qml/AiMathBlock.qml qml/ReadingTextToolTip.qml qml/ReadingContextMenu.qml)
list(APPEND LYRA_READER_QML_FILES qml/ExternalDocumentReload.qml qml/PDFPasswordScreen.qml qml/PageContextMenu.qml)
list(APPEND LYRA_READER_QML_FILES qml/RealSpinBox.qml)
list(APPEND LYRA_READER_QML_FILES qml/LyraChoiceBox.qml qml/LyraMenu.qml qml/LyraMenuItem.qml qml/LyraMenuSeparator.qml)
list(APPEND LYRA_READER_QML_FILES qml/PageBookmarkFlag.qml qml/TranslationChip.qml qml/TranslationTextRegion.qml qml/TranslationPlacement.js)
list(APPEND LYRA_READER_QML_FILES qml/ReadingPointingHand.qml qml/PerformancePanel.qml)
list(APPEND LYRA_READER_QML_FILES qml/ReadingWheelHandler.qml qml/PanelWheelHandler.qml qml/SlidingPanel.qml qml/HomeDocumentGlyph.qml qml/LyraReadingSegmentedPicker.qml qml/ReadingPrimaryButton.qml qml/ReadingTextField.qml qml/ReadingNotice.qml)
foreach(ICON_PATH IN LISTS LYRA_READER_ICONS)
    file(RELATIVE_PATH ICON_RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" "${ICON_PATH}")
    list(APPEND LYRA_READER_QML_FILES "${ICON_RELATIVE}")
endforeach()
set(LYRA_READER_APPEARANCE_FONT "${LYRA_READER_ROOT}/apps/macos/Resources/Fonts/LyraReaderSansSC-Regular.ttf")
set_source_files_properties("${LYRA_READER_APPEARANCE_FONT}" PROPERTIES QT_RESOURCE_ALIAS "fonts/LyraReaderSansSC-Regular.ttf")
list(APPEND LYRA_READER_QML_FILES "${LYRA_READER_APPEARANCE_FONT}")
set(LYRA_READER_QUILL "${LYRA_READER_ROOT}/apps/macos/Support/LyraAIIcon.svg")
set_source_files_properties("${LYRA_READER_QUILL}" PROPERTIES QT_RESOURCE_ALIAS "icons/lyra-quill.svg")
list(APPEND LYRA_READER_QML_FILES "${LYRA_READER_QUILL}")
set(LYRA_READER_INTERLEAF "${LYRA_READER_ROOT}/apps/macos/Support/LyraReader-Interleaf.svg")
set_source_files_properties("${LYRA_READER_INTERLEAF}" PROPERTIES QT_RESOURCE_ALIAS "icons/interleaf.svg")
list(APPEND LYRA_READER_QML_FILES "${LYRA_READER_INTERLEAF}")
qt_add_resources(LyraReader qml_resources PREFIX "/" FILES ${LYRA_READER_QML_FILES})
qt_add_shaders(LyraReader annotation_shaders BATCHABLE PREFIX "/shaders" BASE "shaders" FILES shaders/annotation.vert shaders/annotation.frag shaders/paper.vert shaders/paper.frag)
get_target_property(QT_CORE_LIBRARY_TYPE Qt6::Core TYPE)
if(QT_CORE_LIBRARY_TYPE STREQUAL "SHARED_LIBRARY")
    # System/shared Qt loads QML plugins dynamically; importing nonexistent static
    # plugin targets produces misleading warnings on Debian's split Qt packages.
    set_target_properties(LyraReader PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
endif()
install(TARGETS LyraReader RUNTIME DESTINATION bin)
install(FILES "${LYRA_READER_ROOT}/LICENSE" "${LYRA_READER_ROOT}/THIRD-PARTY-NOTICES.md"
    DESTINATION share/licenses/LyraReader)
install(FILES "${LYRA_READER_ROOT}/apps/macos/Resources/Fonts/OFL.txt" DESTINATION share/licenses/LyraReader/fonts)
install(DIRECTORY licenses/ DESTINATION share/licenses/LyraReader/qt)
if(UNIX AND NOT APPLE)
    install(FILES platform/linux/com.alex.lyrareader.desktop DESTINATION share/applications)
    foreach(ICON_SIZE 16 32 64 128 256 512 1024)
        install(FILES "${LYRA_READER_APP_ICON_DIRECTORY}/${ICON_SIZE}.png"
            DESTINATION "share/icons/hicolor/${ICON_SIZE}x${ICON_SIZE}/apps"
            RENAME com.alex.lyrareader.png)
    endforeach()
    install(FILES "${LYRA_READER_ROOT}/vendor/pdfium-linux/lib/libpdfium.so" DESTINATION bin/lib)
    install(FILES "${LYRA_READER_ROOT}/vendor/pdfium-linux/LICENSE" DESTINATION share/licenses/LyraReader/pdfium)
    install(DIRECTORY "${LYRA_READER_ROOT}/vendor/pdfium-linux/licenses/" DESTINATION share/licenses/LyraReader/pdfium/dependencies)
endif()

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test Network)
    add_custom_target(LyraReaderCheckFixtures
        COMMAND ${Python3_EXECUTABLE} "${LYRA_READER_ROOT}/scripts/make-fixtures.py"
            "${CMAKE_CURRENT_BINARY_DIR}/fixtures" --long-pages 9 --long-name qt-nine-pages.pdf
        BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/fixtures/qt-nine-pages.pdf"
        COMMENT "Generating synthetic Qt reading fixtures"
        VERBATIM)
    qt_add_executable(LyraReaderIconChecks tests/ApplicationIconChecks.cpp src/ApplicationIcon.cpp)
    target_include_directories(LyraReaderIconChecks PRIVATE src)
    target_link_libraries(LyraReaderIconChecks PRIVATE Qt6::Gui)
    qt_add_resources(LyraReaderIconChecks application_icon_check PREFIX "/" FILES ${LYRA_READER_APP_ICON_FILES})
    add_test(NAME LyraReaderIconChecks COMMAND LyraReaderIconChecks)
    set_tests_properties(LyraReaderIconChecks PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test(NAME LyraReaderDesktopEntry
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_desktop_entry.py"
                    "${CMAKE_CURRENT_SOURCE_DIR}/platform/linux/com.alex.lyrareader.desktop")
        set_tests_properties(LyraReaderDesktopEntry PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    # One QTest object/registry, with unchanged slot order and separately compiled bodies.
    # Small QObject headers keep moc from parsing the full test implementations.
    add_library(lyrareader_checks_objects OBJECT
        tests/ReaderChecks.cpp tests/ReaderChecks.h
        tests/ReaderChecksFixtures.h tests/ReaderChecksSupport.h tests/ReaderChecksSupport.cpp tests/ReaderChecksFileManager.cpp
        tests/ReaderChecksPerformance.cpp
        tests/ReaderChecksWindow.cpp tests/ReaderChecksSplit.cpp tests/ReaderChecksReading.cpp tests/ReaderChecksSelection.cpp
        tests/ReaderChecksAnnotations.cpp tests/ReaderChecksAi.cpp
        tests/ReaderChecksSummary.cpp tests/ReaderChecksTranslation.cpp
        tests/ReaderChecksNotes.cpp tests/ReaderChecksContent.cpp tests/ReaderChecksDocument.cpp)
    add_dependencies(lyrareader_checks_objects LyraReaderCheckFixtures)
    target_link_libraries(lyrareader_checks_objects PRIVATE lyrareader_platform Qt6::Test Qt6::Network)
    qt_add_executable(LyraReaderChecks $<TARGET_OBJECTS:lyrareader_checks_objects>)
    target_link_libraries(LyraReaderChecks PRIVATE lyrareader_shell lyra_reader_rust Qt6::Test Qt6::Network)
    qt_add_resources(LyraReaderChecks check_qml_resources PREFIX "/" FILES ${LYRA_READER_QML_FILES} tests/MultiplyCheck.qml)
    qt_add_shaders(LyraReaderChecks check_annotation_shaders BATCHABLE PREFIX "/shaders" BASE "shaders" FILES shaders/annotation.vert shaders/annotation.frag shaders/paper.vert shaders/paper.frag)
    if(QT_CORE_LIBRARY_TYPE STREQUAL "SHARED_LIBRARY")
        set_target_properties(LyraReaderChecks PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
    endif()
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/Testing")
    add_test(NAME LyraReaderChecks COMMAND LyraReaderChecks "${LYRA_READER_ROOT}" -nocrashhandler
        -o -,txt -o "${CMAKE_CURRENT_BINARY_DIR}/Testing/qt-checks.xml,xml")
    add_test(NAME LyraReaderRenderTraceParser COMMAND ${Python3_EXECUTABLE} "${LYRA_READER_ROOT}/scripts/test_qt_render_trace.py")
    add_test(NAME LyraReaderMeasurementParserCompatibility COMMAND ${Python3_EXECUTABLE} "${LYRA_READER_ROOT}/scripts/test_native_scroll_measurement.py")
    set_tests_properties(LyraReaderChecks PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
endif()
