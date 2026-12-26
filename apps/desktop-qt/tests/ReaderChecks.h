#pragma once
#include <QObject>
#include <QString>
#include <QUrl>

class ReaderChecks : public QObject {
    Q_OBJECT
public:
    QString root;
    QString graphicsBackend;
    bool interactiveHandoff = false;
    QString ownedSettingsRoot;
private:
    QUrl capturedChatGptUrl;
private slots:
    void init();
    void initTestCase();
    void wordSelectionAndCursorRespectMargins();
    void pageContextActionsUseCommandIcons();
    void annotationClipboardPastesIndependentObjects();
    void documentSelectionsKeepSharedCopyGeometryAndCancelLatestWork();
    void documentSelectionMarkupAndReadingRequestsKeepEveryPage();
    void documentSelectionPointerKeepsItsGrabAcrossPagesAndVirtualRows();
    void nativeHandoffInteractiveSmoke();
    void readerMenuAndPagePillFollowTheActiveDocument();
    void documentSplitKeepsReadersNavigationAndCommandsIndependent();
    void splitDocumentSelectionsKeepCopyMarkupAndCancellationWithTheirPane();
    void tabMenuMovesAnExistingReaderAfterSplitConfirmation();
    void linkedTabsUnsplitWithoutClosingReaders();
    void nativeTabDropTargetsTheHoveredSplitPane_data();
    void nativeTabDropTargetsTheHoveredSplitPane();
    void documentSplitQuitCollectsBothRealPanes();
    void documentSplitFrozenPreviewsAndTransfersKeepTheirOwners();
    void lyraSplitKeepsTheOriginalAssistantAndNeverSendsDuringRelocation_data();
    void lyraSplitKeepsTheOriginalAssistantAndNeverSendsDuringRelocation();
    void documentSplitCloseProtectsDirtyTabsAndSavesOnlyItsOwner_data();
    void documentSplitCloseProtectsDirtyTabsAndSavesOnlyItsOwner();
    void documentSplitPasswordAndNativeDialogsKeepTheWindowOwner();
    void securePdfPasswordPromptRetriesTheSharedTypedFailure_data();
    void securePdfPasswordPromptRetriesTheSharedTypedFailure();
    void securePdfPasswordPromptRetiresItsOwnerAndLateResults_data();
    void securePdfPasswordPromptRetiresItsOwnerAndLateResults();
    void securePasswordScreenAttachesAfterLaunchAndKeepsOtherWindowsReadable();
    void prereadingPoliciesConsumeTheExplicitTaskWithoutSendingItOnCompletion_data();
    void prereadingPoliciesConsumeTheExplicitTaskWithoutSendingItOnCompletion();
    void failedPrereadingNeedsAnotherExplicitChoiceAndNeverReplaysTheQuestion_data();
    void failedPrereadingNeedsAnotherExplicitChoiceAndNeverReplaysTheQuestion();
    void captureChatGptUrl(const QUrl &url);
    void chatGptSignInIsExplicitAndCancellationSavesNoAccount();
    void chatGptPreferencesKeepChangesFromASecondProcess();
    void connectionModesKeepLegacyGrantsUntilAnExplicitChoice();

    void connectionModeWritesKeepFreshMetadataFromAnotherProcess();

    void settingsConnectionChoiceKeepsHiddenProviderDraftsAndCredentialsLocal_data();
    void settingsConnectionChoiceKeepsHiddenProviderDraftsAndCredentialsLocal();

    void unifiedConnectionRoutesEveryPreviewWithoutSendingOrFallingBack();

    void unifiedConnectionKeepsNotePreviewsReviewedAndLocalEditingAvailable();

    void changingConnectionRetiresAllWindowsTabsAndLateCredentialIntent();

    void chatGptSettingsLabelsFitTheSmallestRestorableWindow_data();
    void chatGptSettingsLabelsFitTheSmallestRestorableWindow();
    void chatGptReasoningFollowsTheAccountAndModel();
    void chatGptModelReloadKeepsTheSavedConnectionWhenAnotherProcessOwnsIt();
    void chatGptPreviewCannotFallBackToANonChatGptConnection();
    void chatGptSelectionPreservesTheReviewedPassage_data();
    void chatGptSelectionPreservesTheReviewedPassage();
    void chatGptRegionPreviewFreezesThePngAndRetiresAnOldAccount();
    void aiStartDoesNotDispatchAfterSynchronousInvalidation_data();
    void aiStartDoesNotDispatchAfterSynchronousInvalidation();
    void chatGptBackgroundReadingUsesTheReviewedConnectionAndStopsOnProfileChange();
    void chatGptInplaceTranslationKeepsItsPreparedAccount();
    void chatGptLayeredSummaryBatchRequiresTheReviewedConnection();
    void objectDragKeepsTheColourBehindTransparentPixels();
    void copiedSelectionsExcludeMarginCountersWithoutChangingRawText_data();
    void copiedSelectionsExcludeMarginCountersWithoutChangingRawText();
    void selectionFallbackKeepsUnicodeScalarsAndOriginalIndices();
    void snapshotRastersIncludePdfAnnotationsWithoutATextureOverlay();
    void pdfPreviewFreezesTheWorkingRevisionAndKeepsTilesAndTextAfterSave();
    void pdfPreviewWheelZoomKeepsTheScrolledPoint();
    void independentPdfPreviewsKeepOwnersDarkNarrowLayoutAndClosePendingReads();
    void aTabMovesIntoAnExistingWindowAndKeepsItsReadersDraftsAndViewStates();
    void existingTargetsRejectActiveDraftsAndAliasesWithoutChangingEitherOwner();
    void existingTargetReentrancyRechecksItsDocumentDraftsAndLifetime_data();
    void existingTargetReentrancyRechecksItsDocumentDraftsAndLifetime();
    void incomingTabsKeepExplicitBlankTabsAndRejectStaleMenuIntent();
    void windowTransferMenuListsLiveOwnersAndUsesPlainTextLabels();
    void blankTargetsKeepAiDraftsAndRejectLateInput_data();
    void blankTargetsKeepAiDraftsAndRejectLateInput();
    void existingWindowMenuCommitsTheSelectedOwnerWithoutCreatingAThirdWindow();
    void longDestinationLabelsKeepTheirWindowNumberAndCompleteDescription_data();
    void longDestinationLabelsKeepTheirWindowNumberAndCompleteDescription();
    void renderTraceRecordsWorkCountsWithoutSchedulingReaderRasters();
    void renderTraceObservesWheelArrivalWithoutTakingTheEvent();
    void renderTraceRecordsAdmittedTexturesInsteadOfCpuReadiness();
    void renderTraceIsOffByDefaultAndEnablingItDoesNotRasterizeAgain();
    void renderTraceKeepsWindowInstancesAndDelayedFrameContentDistinct();
    void renderTraceCountsClippedSceneGeometryAndExcludesThumbnails();
    void renderTraceWriterProtectsExistingFilesAndReportsGapsAndCapacity();
    void renderTraceDistinguishesRevisitImagesAndPreviousLodTiles();
    void renderTraceDoesNotCountAStagingRevisionAsCommittedContent();
    void renderTracePreviewInheritsTheSinkWithoutKeepingItsSourceAlive();
    void movingAnActiveTabKeepsItsReaderAcrossEnginesAndClosesOnlyTheEmptySource_data();
    void movingAnActiveTabKeepsItsReaderAcrossEnginesAndClosesOnlyTheEmptySource();
    void movingOneOfSeveralTabsRewiresNotificationsAndPreservesUndoHistory();
    void tabMovesRefuseDraftsWindowDialogsAndLateCredentialIntentWithoutWriting();
    void tabMovesWaitForVaultWritesAndQueuedCacheHitsWithoutAccessingTheSystemVault();
    void tabMovesWaitForTheirPrintJobAndKeepTheOriginalPdfUntouched();
    void tabMoveKeepsAiStateAfterPendingVaultAndRunningRequestsAreRefused();
    void preparedRequestsKeepTheirWindowSettingsAndNeverSendDuringATabMove_data();
    void preparedRequestsKeepTheirWindowSettingsAndNeverSendDuringATabMove();
    void tabMovesRevalidateReentrantChangesAndDestruction();
    void tabMoveFactoryRechecksTheRequestedTabBeforeClosingTheSource();
    void aTabMoveDoesNotCloseANewBlankTabCreatedByACompletionListener();
    void tabMovesKeepUnlistedPopupInputButAllowTheInvokingTabMenu();
    void tabMovesRefuseDuplicatePhysicalFilesAndAnActiveQuit();
    void nativeTabsReorderAfterHalfTheirWidthAndKeepReaderOwnership();
    void nativeTabDropInsertsAnInactiveReaderAndRejectsUnclaimedOrCancelledOffers();
    void nativeTabDropDetachesOnlyOnItsExplicitTargetAndRechecksStaleHits();
    void contentDraftAppliesBeforeAnInactiveTabIsReordered();
    void qmlPreferencesPersistAsValuesAcrossAProcessRestart();
    void reduceMotionSurvivesRestart();
    void nativePageCacheBudgetValidatesPersistsAndProtectsConcurrentDrafts();
    void performancePanelMeasuresOnlyAttachedWindows();
    void performancePanelUsesTheReaderDrawerAndKeyboard();
    void readerEscapeDismissesTheLatestVisibleLayerAndFindLeavesFocusMode_data();
    void readerEscapeDismissesTheLatestVisibleLayerAndFindLeavesFocusMode();
    void readerCloseKeysUseTheActivePaneAndProtectDirtyTabs();
    void readerAcceleratorsRespectEditorsAndSplitOwnership();
    void assistantHistoryKeepsMountedDraftsAcrossPinnedAndOverlayLayouts_data();
    void assistantHistoryKeepsMountedDraftsAcrossPinnedAndOverlayLayouts();
    void settingsPagesKeepDraftsAndUseNativeCacheAndRegionControls_data();
    void settingsPagesKeepDraftsAndUseNativeCacheAndRegionControls();
    void focusZoomIsTemporaryAndSeparateFromDocumentPositions();
    void focusModePreservesChromeEditorsAndFittedReading_data();
    void focusModePreservesChromeEditorsAndFittedReading();
    void readingPresetActionsUpdateDocumentsAndEmptyWindows_data();
    void readingPresetActionsUpdateDocumentsAndEmptyWindows();
    void settingsReasoningControlsNameTheirValuesAndRevealKeyboardFocus_data();
    void settingsReasoningControlsNameTheirValuesAndRevealKeyboardFocus();
    void generationSettingsKeepProviderDefaultsUnknownValuesAndNewerDrafts_data();
    void generationSettingsKeepProviderDefaultsUnknownValuesAndNewerDrafts();
    void connectionTestRejectsOversizedConfigurationBeforeSerializationOrWorker_data();
    void connectionTestRejectsOversizedConfigurationBeforeSerializationOrWorker();
    void connectionTestSendsOnlyTheSharedPingAndAuditsEveryAttempt_data();
    void connectionTestSendsOnlyTheSharedPingAndAuditsEveryAttempt();
    void connectionTestCancellationReplacementAndOwnerDestruction_data();
    void connectionTestCancellationReplacementAndOwnerDestruction();
    void connectionProbeDoesNotCancelOrReplaceTheForegroundAssistant();
    void settingsConnectionTestShowsReadableResultsWithoutSavingDrafts_data();
    void settingsConnectionTestShowsReadableResultsWithoutSavingDrafts();
    void settingsConnectionTestCancelsLateVaultReplies_data();
    void settingsConnectionTestCancelsLateVaultReplies();
    void globalOutputLanguageDoesNotCancelOrAlterTheFixedConnectionProbe();
    void unreadableGlobalOutputLanguageIsKeptUntilRecovery();
    void globalOutputLanguageCanRetryAfterASettingsWriteFailure();
    void globalOutputLanguagePreservesAnUnappliedSummaryDraft();
    void unknownGlobalOutputLanguageBlocksOnlyNewAiPreparation();
    void globalOutputLanguageKeepsNewerWindowsAndUndoneDrafts();
    void globalOutputLanguageRetiresAnObsoleteCredentialIntent();
    void globalOutputLanguagePreservesRunningAndExplicitTranslationRequests_data();
    void globalOutputLanguagePreservesRunningAndExplicitTranslationRequests();
    void globalOutputLanguageMatchesTheActualReadingRequest_data();
    void globalOutputLanguageMatchesTheActualReadingRequest();
    void preparedUiTasksRetireAfterTheirSourceOrReviewPolicyChanges_data();
    void preparedUiTasksRetireAfterTheirSourceOrReviewPolicyChanges();
    void readingWorkflowSettingsSavePairsOutsideProvidersAndKeepUnknownDrafts_data();
    void readingWorkflowSettingsSavePairsOutsideProvidersAndKeepUnknownDrafts();
    void readingWorkflowRejectsMalformedPairsAndPublishesOnlyTheLatestLanguage();
    void readingWorkflowPairFailureRestoresBothValuesAndRetriesDurably();
    void prereadingSettingsKeepUnknownValuesCancelDraftsAndFollowOtherWindows();
    void automaticPrereadingUsesTheWholeDocumentConnectionWithoutReadingAnyCredential_data();
    void automaticPrereadingUsesTheWholeDocumentConnectionWithoutReadingAnyCredential();
    void visibleTaskReviewRejectsRetiredOwnersAndLateVaultReplies_data();
    void visibleTaskReviewRejectsRetiredOwnersAndLateVaultReplies();
    void auxiliaryAiTasksUseTheSameOptionalReview_data();
    void auxiliaryAiTasksUseTheSameOptionalReview();
    void readingTasksUseAnIndependentOptionalReviewBeforeSending_data();
    void readingTasksUseAnIndependentOptionalReviewBeforeSending();
    void globalOutputLanguageSavesOutsideTheProviderAndReachesEveryReader_data();
    void globalOutputLanguageSavesOutsideTheProviderAndReachesEveryReader();
    void settingsProviderFieldsHaveVisibleBoundariesAndKeepDraftsPrivate_data();
    void settingsProviderFieldsHaveVisibleBoundariesAndKeepDraftsPrivate();
    void settingsCheckboxesHaveVisibleBordersAndKeyboardFocus_data();
    void settingsCheckboxesHaveVisibleBordersAndKeyboardFocus();
    void generationOptionsUseEveryApiRequestEntryAndMatchTheActualBody_data();
    void generationOptionsUseEveryApiRequestEntryAndMatchTheActualBody();
    void generationOptionsRejectNonJsonValuesBeforeAnyProviderDefault_data();
    void generationOptionsRejectNonJsonValuesBeforeAnyProviderDefault();
    void reasoningSettingsInspectTheActualWireFieldAndRejectNewInvalidDrafts_data();
    void reasoningSettingsInspectTheActualWireFieldAndRejectNewInvalidDrafts();
    void readingSettingsAnnounceCurrentAndUnknownValues_data();
    void readingSettingsAnnounceCurrentAndUnknownValues();
    void readingPresetSettingsKeepDraftsUnknownValuesAndNewerWindowChoices();
    void reentrantReadingPresetsNeverLeaveAWindowWithAnOldPair();
    void readingPresetPublishingGuardsClosedAndReentrantWorkspaces();
    void regionConversationStylesKeepTheirDraftsAndGuardReentrantWindowOwners();
    void regionConversationStylesKeepTheirFrozenCaptureAndPreview_data();
    void regionConversationStylesKeepTheirFrozenCaptureAndPreview();
    void settingsCredentialOnlyChangesStillInvalidatePendingReadsWithoutSystemVaultAccess();
    void auxiliaryGeometryClampsBeforeConvertingSavedValues();
    void auxiliaryGeometryPreservesPreferredSizeWhenAnOutputClampsIt();
    void preferencesKeysOpenSettingsWithoutADocumentAndYieldToItsWindow();
    void settingsAreIndependentTransientWindowsWithSafeReopenAndOwnerLifetime();
    void displayCalibrationValidatesPhysicalMetrics();
    void calibratedActualSizeAndFitPresetsPreservePageAndState();
    void singlePageFitsOnlyAfterARealViewportHeightChange();
    void fittedPagesUseBalancedContentSpacingAndCanonicalPositions();
    void toolbarMenusAnchorAndOwnTheirKeyboard_data();
    void toolbarMenusAnchorAndOwnTheirKeyboard();
    void closingSearchRejectsLateResultsAndReturnsToReadingKeys();
    void ordinaryDocumentEdgesUseSharedSpacingAndCanonicalAnchors_data();
    void ordinaryDocumentEdgesUseSharedSpacingAndCanonicalAnchors();
    void nightNeutralEdgesMatchTheSharedCoverageGolden();
    void scientificCpuFastPathsMatchGrayAlphaAndNearNeutralColours_data();
    void scientificCpuFastPathsMatchGrayAlphaAndNearNeutralColours();
    void scientificCropColoursFollowThemeWithoutAnotherRaster();
    void sectionPreviewKeepsPrintedReferencesSelectableAndSeparate_data();
    void sectionPreviewKeepsPrintedReferencesSelectableAndSeparate();
    void imagePreviewFitsItsCropWithoutRepeatingTheCaption();
    void referencePreviewTypographyFollowsTheCitationCard_data();
    void referencePreviewTypographyFollowsTheCitationCard();
    void referencePreviewAutoSizingUsesBodyAndHonoursManualSize();
    void previewImageWidthKeepsSubpointLayoutAndRejectsStaleSources();
    void cropReplacementsRejectQueuedPixelsAndReleaseClosedResources();
    void singlePageOrdinaryZoomKeepsBothDocumentEdges_data();
    void singlePageOrdinaryZoomKeepsBothDocumentEdges();
    void fittedPresentationSurvivesHistorySaveAndPointerZoom_data();
    void fittedPresentationSurvivesHistorySaveAndPointerZoom();
    void fittedUnequalSpreadsKeepABoundedVisibleSetAndDiscardStalePadding();
    void viewportResizeRejectsOldTabsAndPreservesRestoredPercent();
    void layoutChangesKeepTheChosenPercentageAndPageAnchor();
    void cooperativeIndexesYieldCancelAndPublishOnlyCompletedCollections();
    void cooperativeIndexIgnoresThumbnailsAndCancelledQueueItemsButWaitsForRunningRaster();
    void coldCitationQueriesUseTheCooperativeReferenceGate();
    void indexQueriesCancelOnTabSwitchTabCloseAndGlobalQuit();
    void previewIndexesShareTheFrozenSourceAndKeepIndependentCancellation();
    void concurrentWindowsKeepFrozenIndexesAndRasterConsumersIndependent();
    void sharedNavigationControllerKeepsFullPayloadAndTheTwentyEntryPolicy();
    void readingBackForwardRestoresSelectionFractionalZoomAndBothLayoutAnchors_data();
    void readingBackForwardRestoresSelectionFractionalZoomAndBothLayoutAnchors();
    void readerShortcutsDoNotCaptureKeysFromTheNativeOpenDialog();
    void filePickerWaitsForTheFirstRowsAfterAReadyEmptySnapshot();
    void filePickerKeepsKeyboardSelectionValidAfterEnteringASmallerFolder();
    void navigationKeysBelongToTheFocusedReaderInsteadOfTransientAncestors();
    void tabMenuKeepsItsOwnerAndStopsWhenCloseIsCancelled();
    void fileManagerSelectsTheClickedDocumentAndHandlesMissingSupport();
    void recentHistoryIsSharedByAllReaderWindows();
    void accessibleTabsExposeSelectionAndActivationAfterAsyncLoads();
    void requestedWindowRegionOverridesSavedFirstPagePosition();
    void latePageZoomPreservesTheVisiblePointAndReadingPosition_data();
    void latePageZoomPreservesTheVisiblePointAndReadingPosition();
    void viewportPolishKeepsAnExplicitFacingPage();
    void overviewReflowsMixedPagesAndTargetsInsertionGaps();
    void pageOverviewSupportsAccessibleSelectionAndKeyboardReading();
    void pageMenusTargetTheirOwnRevisionAndResetRotation();
    void homeUsesCachedCoversAndMacLayout_data();
    void homeUsesCachedCoversAndMacLayout();
    void recentCoversReuseCompletedRastersWithoutReopeningSources();
    void recentCoverCacheRejectsTraversalChangedBytesAndOversizedHeaders();
    void recentDocumentsAndNarrowWindowRemainKeyboardReachable();
    void settledPageRasterCoversItsScreenPixels_data();
    void settledPageRasterCoversItsScreenPixels();
    void screenTextRasterKeepsIndependentOpaqueAndCropContracts();
    void readerScenePreservesScreenTextAtFractionalPlacement_data();
    void readerScenePreservesScreenTextAtFractionalPlacement();
    void settledPageKeepsNativeRasterPixels();
    void pagedReadingTurnsByScreenAndKeepsSpreadsTogether();
    void readerWheelUsesScreenLinesAndAppliesPreciseMotionOnce_data();
    void readerWheelUsesScreenLinesAndAppliesPreciseMotionOnce();
    void pointerZoomPreservesThePointOnLateVirtualRows_data();
    void pointerZoomPreservesThePointOnLateVirtualRows();
    void toolbarFeedbackAndSelectedAccessibilityFollowMac_data();
    void toolbarFeedbackAndSelectedAccessibilityFollowMac();

    void sidebarSegmentsKeepMacSurfacesAndPressedFeedback_data();
    void sidebarSegmentsKeepMacSurfacesAndPressedFeedback();

    void outlineRowsKeepMacHierarchyAndCompactTargets_data();
    void outlineRowsKeepMacHierarchyAndCompactTargets();

    void outlineDisclosureAndReadingHighlightFollowTheNativeBaseline();

    void upstreamOutlinePositionsReachTheExistingQtNavigation();

    void outlineModelPreservesSourceHierarchyAndMatchesVisibleAncestors();

    void outlinePresentationBoundsDoNotAlterSourceTitles();

    void outlineKeyboardDisclosureAndTabOwnershipRejectStaleActions();

    void annotationColourMenuKeepsMacExpandedFeedback_data();
    void annotationColourMenuKeepsMacExpandedFeedback();

    void pageCornerBookmarksKeepFixedHoverGeometryAndCreateTheAnchoredDefault_data();
    void pageCornerBookmarksKeepFixedHoverGeometryAndCreateTheAnchoredDefault();


    void pageCornerBookmarksFollowZoomFacingScrollAndRejectLateOwners();

    void pageCornerBookmarksRemainLocalOnReadOnlyPdfKinds_data();
    void pageCornerBookmarksRemainLocalOnReadOnlyPdfKinds();

    void bookmarkSidebarKeepsMacRowsAndAnchoredEditor_data();
    void bookmarkSidebarKeepsMacRowsAndAnchoredEditor();

    void bookmarkEditorRejectsChangedReadersAndKeepsWriteFailures();

    void bookmarkOptionsUseSharedMovesAndUnchangedDoneKeepsTheDocumentClean();

    void primaryCategoriesDoNotFollowDocumentDrawers();

    void primaryCategoryBoundsFollowZoomDividerAndSearch();

    void toolbarHierarchyAndLyraToolsMatchMac();
    void thumbnailViewportSurvivesSpreadChanges();
    void thumbnailInsetsPreservePageEdgesAspectAndScreenDensity();
    void tabAddReturnsHomeWithoutOpeningAFilePickerOrLosingTheReader();
    void homeAndTabsKeepPageOperationTargetsWithTheirReader_data();
    void homeAndTabsKeepPageOperationTargetsWithTheirReader();
    void freshReadersRestorePositionWithoutInheritingPageOperationTargets_data();
    void freshReadersRestorePositionWithoutInheritingPageOperationTargets();
    void savedPageOperationTargetsRejectInvalidOrForeignSettings_data();
    void savedPageOperationTargetsRejectInvalidOrForeignSettings();
    void homeContentTransitionKeepsFailedAndLateDrafts_data();
    void homeContentTransitionKeepsFailedAndLateDrafts();
    void homeKeepsItsSurfaceWhileParkedTabsCloseAndOpen();
    void movingTabsToAndFromHomePreservesEveryDocumentOwner();
    void homeRejectsReentrantReaderChanges();
    void homeTransitionAllowsSynchronousWindowOwnerRetirement_data();
    void homeTransitionAllowsSynchronousWindowOwnerRetirement();
    void activeTabCornersRevealTheStripBackground();
    void tabAddButtonFollowsTheLastTabInScrollableContent();
    void nativeRevealCurvesFollowMacTimingInsteadOfPolynomialApproximation();

    void commandMenusSelectTheFirstEnabledRowAndWrapWithoutOpeningDisabledCommands_data();
    void commandMenusSelectTheFirstEnabledRowAndWrapWithoutOpeningDisabledCommands();

    void annotationColourMenusKeepMacSlotsAndActivateThePreviewedChoice_data();
    void annotationColourMenusKeepMacSlotsAndActivateThePreviewedChoice();

    void longCommandMenusScrollToKeyboardChoicesAndContainAnEmptyActionSet();

    void nativeGeometryActivitySettlesHiddenWindowsAndRejectsOldTargets();

    void windowSizeChangesFinishChromeMotionBeforeTheNextFrame_data();
    void windowSizeChangesFinishChromeMotionBeforeTheNextFrame();

    void sidePanelDrawersKeepFixedContentAndPauseRasterDemand_data();
    void sidePanelDrawersKeepFixedContentAndPauseRasterDemand();
    void lyraWorkspaceButtonsToggleTheDockWithoutClosingTheirRow();
    void firstFitUsesConfiguredWindowWidth();
    void initialFitWaitsForSettledSidePanelGeometry();
    void thumbnailModifiersPreserveTheReadingPageAndUseTheRetainedAnchor_data();
    void thumbnailModifiersPreserveTheReadingPageAndUseTheRetainedAnchor();
    void pageSelectionTargetsAndAnchorFollowPageRevisionUndo();
    void pageSelectionControlRejectsMalformedInputsAndTransientAnchorsNeverPersist();
    void pageSelectionAdapterMatchesTheSharedTransitionMatrix();
    void annotationRecoveryBelongsToTheConfirmedReaderAndGeneration();
    void thumbnailActivationMovesThePageSelectionBorder_data();
    void thumbnailActivationMovesThePageSelectionBorder();
    void sidePanelsUseDocumentWheelUnits_data();
    void sidePanelsUseDocumentWheelUnits();
    void thumbnailsReduceSupersampledHairlinesBeforePublishing();
    void wholeWindowSurvivesTextureReplacementAndPageJump();
    void realPdfRendersWithOwnedPixels();
    void latestOpenWinsAndWindowsAreIndependent();
    void badPathIsAnErrorAndClosingDuringWorkIsSafe();
    void multiplyHighlightPreservesBlackTextOnEveryBackend();
    void liveTextSelectionPreservesInkAndMarkupUsesTheSameContinuousLine();
    void printingUsesImmutableEditedPagesAndKeepsTheSourceUntouched_data();
    void printingUsesImmutableEditedPagesAndKeepsTheSourceUntouched();
    void typedSignaturesUseInstalledFontsAndOnlyPlaceAfterConfirmation();
    void drawnSignaturesKeepMultipleVectorPathsInOneUndoAndSavedInk();
    void drawnSignatureCancelClearAndSameUrlReopenCannotPlaceOldStrokes();
    void pictureSizesUseSharedDefaultsAndStalePickersCannotArmANewGeneration();
    void typedSignatureConfirmationIsBoundBeforeOpeningAndRejectsSameUrlReopens();
    void annotationInspectorKeepsSharedLimitsAndFractionalPointsWithoutWritingOnOpen();
    void smallFileTextAdoptionSurvivesCacheReloadAndPdfSave();
    void stampsAndSignaturesUseNativeGesturesAndPreserveTransparentPixels();
    void partialInkErasurePreviewsCutsCancelsAndProtectsPdfReviewThreads();
    void partialInkErasureCrossesPageGapsInOneUndo_data();
    void partialInkErasureCrossesPageGapsInOneUndo();
    void annotationGeometryUsesRealGesturesAndOneUndoPerGesture();
    void fileReplyThreadsShowHiddenCrossPageAndMalformedChains();
    void annotationRedactionIsRetiredAndCannotWriteTheSource();

    void formWidgetsEditOnThePageAndSaveAnIsolatedSnapshot();
    void mergeAndSplitDialogsUseVerifiedWritersAndCarryRemappedMarks();
    void aiDockIsIndependentResizableAndKeepsDraftsWhenClosed();
    void documentPrereadingPausesAiWhilePdfTabsAndCancellationRemainUsable();
    void documentReadingConsolidatesExactBodiesCachesAndEnrichesOnlyNewPreviews();
    void documentReadingFailureRetrySettingsAndReopenKeepTheReaderUsable();
    void documentReadingPopupKeyboardAndNarrowPayloadStayLocal_data();
    void documentReadingPopupKeyboardAndNarrowPayloadStayLocal();
    void documentInformationBibtexSupportsKeyboardInspectionWithoutWriting();
    void documentInformationLongBibtexFlowsWithoutObscuringActions_data();
    void documentInformationLongBibtexFlowsWithoutObscuringActions();
    void documentInformationHeaderAndPropertiesStayReadableWithoutWriting_data();
    void documentInformationHeaderAndPropertiesStayReadableWithoutWriting();
    void recognisedMetadataCorrectionsStayWithTheirDocument_data();
    void recognisedMetadataCorrectionsStayWithTheirDocument();
    void metadataDraftResetRetainsANewerReentrantDocument();
    void exportSavePanelsSuggestOriginalNamesAndResetTheirFormat_data();
    void exportSavePanelsSuggestOriginalNamesAndResetTheirFormat();
    void exportSavePanelFollowsOriginalIdentityAcrossWorkingRevisionsAndReopens_data();
    void exportSavePanelFollowsOriginalIdentityAcrossWorkingRevisionsAndReopens();
    void documentPropertiesDraftsKeepTheirOwnerAndUseDirtyWriteGates_data();
    void documentPropertiesDraftsKeepTheirOwnerAndUseDirtyWriteGates();
    void documentQuestionUsesRetrievedSourcesAndRejectsUnsentCitations();
    void documentChatKeepsBoundedCompletedAndCancelledHistoryButExcludesFailures();

    void aiToolbarViewsUseOneHeaderAndKeepReviewDrafts_data();
    void aiToolbarViewsUseOneHeaderAndKeepReviewDrafts();

    void readingSourceSegmentsKeepLabelsStillAndFollowOnlyTheCandidate_data();
    void readingSourceSegmentsKeepLabelsStillAndFollowOnlyTheCandidate();

    void selectedSummaryFreezesFilteredTextAndRequiresExplicitSend();

    void sidebarTranslationPairsOnlyApprovedParagraphs();

    void sidebarTranslationHistoryReopensAndReplaysTheSavedRange();

    void readingSourceHighlightUsesAbsoluteDeadlinesAndRejectsStaleWork();

    void readingSourceHighlightPaintsNativeTransientQuads_data();
    void readingSourceHighlightPaintsNativeTransientQuads();

    void readingSourceCardsSelectAndCopyCanonicalNativeRanges_data();
    void readingSourceCardsSelectAndCopyCanonicalNativeRanges();

    void inlineReadingDisclosuresUseNativeGlyphBoundariesAndLeaveAttachmentsIntact();

    void termControlPacketsRejectMalformedInputWithoutMutatingTheOwner();

    void translationTermsUseAnIndependentReviewedPopover_data();
    void translationTermsUseAnIndependentReviewedPopover();

    void termCancellationAndLatePreparationNeverReplaceTheMainRequest();

    void termChatGptAdmissionUsesItsOwnPreviewAndKeepsTheExistingGrant();

    void translationTimelineScrollsLazilyAndReplaysOnlyTheReviewedSource_data();
    void translationTimelineScrollsLazilyAndReplaysOnlyTheReviewedSource();

    void translationLanguagePickerPreservesReviewedValues_data();
    void translationLanguagePickerPreservesReviewedValues();

    void summaryTaskMatchesReferenceOrderAndScopeCaches_data();
    void summaryTaskMatchesReferenceOrderAndScopeCaches();

    void summarySectionsFollowMacHeadingAndLiteralBoundaries_data();
    void summarySectionsFollowMacHeadingAndLiteralBoundaries();

    void documentChatReferenceControlsReviewBeforeSending_data();
    void documentChatReferenceControlsReviewBeforeSending();

    void documentChatReopensSeparateLocalConversations();

    void acceptedChatClearsOnlyTheSentDraftAndRestoresTheNextDraft_data();
    void acceptedChatClearsOnlyTheSentDraftAndRestoresTheNextDraft();

    void documentChatDraftsSurviveTabCloseAndProtectNewerWindowChanges();

    void interruptedWholeSummaryKeepsHistoryAndThePreviousUnderstanding_data();
    void interruptedWholeSummaryKeepsHistoryAndThePreviousUnderstanding();

    void interruptedSummaryTeardownAndSynthesisKeepTheCompletedParts_data();
    void interruptedSummaryTeardownAndSynthesisKeepTheCompletedParts();

    void wholeSummaryUiContinuesTheApprovedTaskWithExactSynthesis_data();
    void wholeSummaryUiContinuesTheApprovedTaskWithExactSynthesis();

    void ownedSummaryPreparationAndCancellationAllowSynchronousControllerDestruction_data();
    void ownedSummaryPreparationAndCancellationAllowSynchronousControllerDestruction();

    void ownedWholeSummaryReviewKeepsTheAnalysisAndExactBody_data();
    void ownedWholeSummaryReviewKeepsTheAnalysisAndExactBody();

    void ownedSummaryKeepsOneAnalysisAcrossExplicitSynthesis_data();
    void ownedSummaryKeepsOneAnalysisAcrossExplicitSynthesis();

    void ownedSummaryControllerDestructionCancelsTransportAndReleasesTheAnalysis_data();
    void ownedSummaryControllerDestructionCancelsTransportAndReleasesTheAnalysis();

    void wholeSummaryExplicitApiRequiresSeparateSynthesisStart();

    void wholeSummaryReusesOnlyTheMatchingLocalFormatAndSource();

    void wholeSummaryAndOptionalReadingShareTheLiveDocumentClaim();

    void readingSidebarListsSharedNotesAndTaskHistoryWithoutSending_data();
    void readingSidebarListsSharedNotesAndTaskHistoryWithoutSending();

    void readingNotesKeepOneCompleteSummaryAndRestoreWithoutSending();



    void commandCompletionAllowsDestructionFromItsNotifications_data();
    void commandCompletionAllowsDestructionFromItsNotifications();
    void commandCompletionDoesNotReplaceANewerReentrantPageRevision();

    void commandCompletionDoesNotPublishAfterANotificationReopensTheDocument();

    void readingScrollMemoryOwnsOnlySettledNativePresentation();

    void readingScrollMemoryHandlesNativeListOriginsAndHeaders();

    void readingTaskScrollPositionsFollowTheDocumentWithoutRequests_data();
    void readingTaskScrollPositionsFollowTheDocumentWithoutRequests();

    void readingMathSurvivesSummaryAndNoteHosts();
    void macInteropMathCapturesAndCopy();

    void readingMarkdownKeepsNativeBlocksAndSafeInlineSemantics();

    void readingMarkdownKeepsFormulaContextsIndependent();

    void readingMathKeepsBlockSourcesAndInlineFallbackMetadata();

    void readingMathSourceMenuAndInlineHintsUseNativeControls_data();
    void readingMathSourceMenuAndInlineHintsUseNativeControls();

    void readingMarkdownPlansBoundedNativeCodeBlocks();

    void readingMarkdownTablesExposeNativeCellsWithinTheSharedBudget();

    void readingMathFallbackExplainsOnlyUnrenderedDisplayExpressions();

    void readingMarkdownUsesRealNativeResultControls_data();
    void readingMarkdownUsesRealNativeResultControls();

    void aiMathUsesNativeMarkupWithoutChangingTheOriginalResponse_data();
    void aiMathUsesNativeMarkupWithoutChangingTheOriginalResponse();

    void readOnlyAiAnswersRevealTheirKeyboardCursor_data();
    void readOnlyAiAnswersRevealTheirKeyboardCursor();
    void keyboardHistoryInspectionStopsConversationTailFollowing();
    void ordinaryQtAiRequestMappingKeepsItsFrozenSyntheticWireBodies();

    void summaryLanguageAppliesOnlyToTheNextExplicitUnitPreview_data();
    void summaryLanguageAppliesOnlyToTheNextExplicitUnitPreview();

    void summaryLanguageEditorRejectsQueuedEditsAfterTabAndDocumentChanges();

    void summaryLanguageApplyRetiresReentrantPreparationWithoutLabellingOrdinaryAnswers();

    void summaryCacheReadSurvivesControllerDeletionDuringCommandAdmission();
    void annotationSidebarProjectionKeepsDocumentOrderAndReplyRoots();

    void annotationCreatedDatesUseNativeLocaleAndRejectInvalidInstants();

    void nativePassageOffsetProjectionRejectsOversizedDocumentsBeforeMapping();

    void annotationPassageNativeTextKeepsInkAndSeparateDecorationColours();

    void annotationPassageSidebarGroupsMarksAndKeepsNotesReadOnly_data();
    void annotationPassageSidebarGroupsMarksAndKeepsNotesReadOnly();

    void annotationPassageSidebarKeepsQuotesLocalReadableAndRevisionScoped_data();
    void annotationPassageSidebarKeepsQuotesLocalReadableAndRevisionScoped();
    void annotationPassageQueriesRejectLateReadersAndKeepTheDocumentModelPrivate();

    void inplaceTranslationChipsKeepMacSurfacesAndIndependentActions_data();
    void inplaceTranslationChipsKeepMacSurfacesAndIndependentActions();

    void inplaceTranslationChipsShowPendingAndFailureWithoutImplicitSend_data();
    void inplaceTranslationChipsShowPendingAndFailureWithoutImplicitSend();

    void inplaceTranslationRowsCancelIndividuallyAndRetryOnlyAfterPreview();

    void inplaceTranslationControlsChooseVisiblePiecesAndAvoidTextAndTears();

    void inplaceTranslationFitDecisionsStayInPdfPointsAcrossDisplayScales();

    void inplaceTranslationShortAnswersFitWithoutDisclosureAcrossZoom();

    void inplaceTranslationKeepsPreviewCacheAndPaperGeometry_data();
    void inplaceTranslationKeepsPreviewCacheAndPaperGeometry();
    void inplaceTranslationSelectionActionsSwitchLocallyAndRejectStaleMenus();

    void inplaceTranslationSelectionRetryOnlyPreviewsTheFailedSubset();

    void inplaceTranslationCanvasKeyboardSelectionKeepsTheExplicitSendBoundary();

    void inplaceTranslationOriginalModeFollowsRevisionsAndUndoWithoutRequests();

    void inplaceTranslationResetNotificationsRespectControllerLifetime();

    void inplaceTranslationRejectsAStalePreviewAndCancelledAdmission();

    void summaryCacheReopensCompletedBatchAndSingleRowsWithoutRequests_data();
    void summaryCacheReopensCompletedBatchAndSingleRowsWithoutRequests();
    void summaryCacheCancelKeepsOnlyCompletedRowsAndTheNextPreviewSendsNothing();
    void layeredSummaryBatchKeepsCanonicalBodiesConcurrencyAndRowIdentity_data();
    void layeredSummaryBatchKeepsCanonicalBodiesConcurrencyAndRowIdentity();
    void layeredSummaryBatchStopsQueuedRequestsAndDropsOldDocumentCallbacks();

    void singleSummaryUnitPreviewSendCancelAndRetryUseTheExistingTransport_data();
    void singleSummaryUnitPreviewSendCancelAndRetryUseTheExistingTransport();
    void summaryUnitAndOrdinaryPreviewsRejectReentrantAndStaleIntent();
    void layeredSummaryCatalogUsesLocalCoverageAndPreservesThePreparedRequest_data();
    void layeredSummaryCatalogUsesLocalCoverageAndPreservesThePreparedRequest();
    void summaryCatalogKeepsPerTabDataAndRejectsLateInspectionsAfterReopenOrRevision();
    void summaryCatalogRevalidatesReentrantDocumentChangesAndDestructionBeforeQuerying();
    void aiWorkspacesKeepIndependentDraftsResultsAndExactPreviews();
    void documentChatStopsFollowingWhenTheReaderScrollsUp();
    void aiDrawerLeavesOverviewWithoutForcingAToolRowOrLosingTheViewport();
    void aiDrawerDefersToTheContentDraftAndDoesNotDismissAFailedEdit();
    void longAiQuestionsKeepTheirCaretAndTextInsideTheComposer();
    void aiComposerExternalTextStaysUnchangedUntilARealEdit_data();
    void aiComposerExternalTextStaysUnchangedUntilARealEdit();
    void closingAiWithAComposerFocusedReturnsKeyboardUndoToTheDocument();
    void auditViewerWorksWithoutAPdfAndClearsOnlyTheReviewedLocalSnapshot();
    void regionPaperGrowsWithStreamWithoutReplanningEachChunk();

    void regionQuestionsCaptureOnceAndSendOnlyTheExplicitPreview();
    void regionPaperUnfoldClipsNativeTextAndHoldsRasterDemand_data();
    void regionPaperUnfoldClipsNativeTextAndHoldsRasterDemand();
    void regionPaperMotionsFinishOnReopenNavigationAndDocumentChanges();
    void regionPaperKeepsUnequalRowsDraftsAndDistantReadingAnchors_data();
    void regionPaperKeepsUnequalRowsDraftsAndDistantReadingAnchors();
    void offscreenNoteBadgesReleaseTheirPaintObjects();
    void readingANoteAndEnteringEditPreserveRawTextUntilInput();
    void inlineNoteLookupsWarmEvictedVisibleTextAndDropOldSources();
    void sidebarMenuTargetsOneMarkAndNeverAReply();
    void replySidebarRowsJumpToTheirRootAndRetainReplyIdentity();
    void sameLayoutContentRevisionsKeepAWholePageUntilReplacementIsReady_data();
    void sameLayoutContentRevisionsKeepAWholePageUntilReplacementIsReady();
    void revisionFallbackRetiresForFailuresPressureAndIdentityChanges_data();
    void revisionFallbackRetiresForFailuresPressureAndIdentityChanges();
    void closingDuringARevisionReleasesTheOldSceneAndPixelLeases();
    void stickyNotePaletteUsesPaperTokensInEveryInteractionState_data();
    void stickyNotePaletteUsesPaperTokensInEveryInteractionState();
    void foldedNoteGlyphsHaveCompleteOpaqueArtworkAndBoundedTextures();
    void readingTargetsPrepareOnlyOnDemandAndHoverUsesNoEngineQueries_data();
    void readingTargetsPrepareOnlyOnDemandAndHoverUsesNoEngineQueries();
    void readingTargetWorkersBoundAdmissionCancelAndRetireWithoutTheirReader();
    void readingTargetsInvalidateOnSameUrlReopenAndWorkingRevision();
    void readerCursorUsesCachedTargetsAndExcludesArmedToolsAndPaperGaps();
    void passivePointingHandsKeepReadingControlsEnabledAndKeyboardOperable_data();
    void passivePointingHandsKeepReadingControlsEnabledAndKeyboardOperable();
    void commonToolbarButtonsUseAnEnabledOnlyPointingHandWithoutConsumingClicks();
    void noteBadgesFollowTheReaderCanvasPointer_data();
    void noteBadgesFollowTheReaderCanvasPointer();
    void inlineCommentsReuseFullLineAnchorsWithoutAdoptingOrMovingPdfBytes();
    void noteReadingDoesNotWriteAndInlineEditorsKeepTheirOwnText();
    void fileNoteReadingOnlyAdoptsOnAnExplicitBodyEditAndSavesItsContents_data();
    void fileNoteReadingOnlyAdoptsOnAnExplicitBodyEditAndSavesItsContents();
    void newNotesMarkupAndRotatedVirtualPagesKeepOneAnchoredPaper();
    void regionAutosaveThrottlesDraftsAndKeepsPartialStreamsBeforeClose();
    void regionAutosaveFailurePreservesDraftsAndDeferredClearKeepsLateInput();
    void regionAutosaveFlushesHiddenTabsAndEveryWindowBeforeGlobalQuit();
    void regionAutosaveSurvivesAbruptProcessExitWithAnUnfinishedAnswer();
    void regionContinuationReopensFrozenSnapshotsAndProtectsPendingPreviews();
    void blockedRegionKnowledgeNoteRemainsKeyboardReadable();
    void regionNotesEmptyActionAndSavedAnswerPreviewsStayLocal();
    void savedRegionNotesRetainCapturesLateDraftsAndKnowledgeAcrossReopen();
    void damagedRegionHistoryShowsItsReadablePrefixWithoutAllowingWrites();
    void interleafGeneratedKnowledgeRequiresSendAndAtomicSave();

    void readingThoughtsAutosaveBelongsToTheReaderAndKeepsLateNativeInput();

    void regionPreviewWaitsForConcurrentLocalReadsWithoutSending();

    void interleafKnowledgeImportsWithoutSendingAndDefersToNativeNoteEdits_data();
    void interleafKnowledgeImportsWithoutSendingAndDefersToNativeNoteEdits();

    void readingNoteSourcesRestoreOnlyVerifiedLocalConversations_data();
    void readingNoteSourcesRestoreOnlyVerifiedLocalConversations();
    void previewOwnershipDoesNotMakeAnEmptyTabContainUserInput();
    void readingNoteUpdateConsumesTheGlobalReviewChoice_data();
    void readingNoteUpdateConsumesTheGlobalReviewChoice();
    void readingNoteSuggestionsRequireExactPreviewAndExplicitReview();

    void readingNoteDraftsAndFailedSavesBlockCloseAndKeepLateText();
    void cancelledRegionCapturesReleaseTheirBudgetAndRejectOldDocuments();
    void regionPaperStateKeepsSourceRowsAndRejectsLatePlans();
    void aiPreviewStreamingCancellationAndTabsUseTheRealLocalTransport();
    void sessionCredentialsReuseSuccessfulReadsAndRejectStaleOrFailedReplies();
    void credentialChangesInvalidateOtherWindowsAndQueuedCacheHits();
    void changingAiSettingsRejectsAnOldPendingCredentialReply();
    void secureCredentialRoundTripUsesAnIsolatedEphemeralAccount();
    void coldNarrativeCitationsAndBooktabsPreviewTheIndexedRegion();
    void realLockedPapersUseNativeReferenceCrops();
    void documentCommentsStayLiteralAndDoNotLoadRemoteImages();
    void pageTextViewExposesReadOnlyAccessibleTextAndKeyboardSelection();
    void performanceFramesRequireSceneSyncAfterReadiness();
    void renderingPerformanceRecordsRealQueueLatencyFramesAndRss();
    void scrollbarDragTracksQtInputTextureReadinessAndResidualWork();
    void revisionThumbnailsReuseOnlyMappedPages();
    void redactionNeverReusesAnEditedThumbnailOrItsPreview();
    void revisitBackdropCacheIsBoundedAndKeepsItsResidentLease();
    void distantRevisitsUseCachedContentAndUnloadedPaperFollowsAppearance();
    void completedBackgroundPixelsStayChargedWhileTheGuiIsBusy();
    void liveRenderBudgetsResistContentionAndReleaseHiddenWindows();
    void nativeTilePlanArrayLayoutSupportsMultiplePagesAndOwnsItsBuffer();
    void paperViewportMapsDisplayDemandWithoutDemandingConversationRows();
    void nativePaperBatchPreservesPacketShapesAndRejectsPartialOutput();
    void paperArtworkUsesOneTextureAndOriginalUvs_data();
    void paperArtworkUsesOneTextureAndOriginalUvs();
    void paperArtworkDelegatesKeepDisplayCullingAndSourceRecords();
    void paperStaticTextPreservesSourceLayoutAndPaintInstances_data();
    void paperStaticTextPreservesSourceLayoutAndPaintInstances();
    void paperResizeHandlesMapCornersAndIgnoreGapSamples();
    void paperContentPointerSkipsGapHitsAndKeepsRedactionInSourceSpace();
    void paperPlacedEditorKeepsNativeFocusAndNeverAuthorsTheGap();
    void paperFormWidgetsRetainTheirNativeSelectionAndSourceRectangles();
    void paperContentEditorMovesWithoutChangingItsPdfCommandBounds();
    void paperPointerSelectionAndInkSkipTheGap_data();
    void paperPointerSelectionAndInkSkipTheGap();
    void eraserPaperGapDoesNotCutHiddenInkAndTheVisibleSweepHasOneUndo();
    void paperSegmentsKeepPixelsTexturePayloadAndRasterDemand_data();
    void paperSegmentsKeepPixelsTexturePayloadAndRasterDemand();
    void rasterVisibilityNotifiesForPausedBandsOwnersAndWindowVisibility();
    void retainedOffscreenPagesDoNotAnimateTheirLoadingIndicators();
    void visibleTileWorkersAdvanceWithoutPerTileGuiHandoffs();
    void cancellingAnAdmittedTileGroupDoesNotPublishOrStrandRequests();
    void lateTileGroupsRespectDocumentGenerationAndReaderClosure_data();
    void lateTileGroupsRespectDocumentGenerationAndReaderClosure();
    void completedTileGroupsCannotPublishIntoAReplacementDocument();
    void deepZoomAcrossRetainedTabsSettlesWithoutAnAnimationLoop_data();
    void deepZoomAcrossRetainedTabsSettlesWithoutAnAnimationLoop();
    void exactTilesPreserveLcdInkAtFractionalScenePlacement_data();
    void exactTilesPreserveLcdInkAtFractionalScenePlacement();
    void screenPixelSamplingKeepsEveryTexelAtFractionalOrigins_data();
    void screenPixelSamplingKeepsEveryTexelAtFractionalOrigins();
    void rhiPixelSamplingTracksSplitPaperAndLiveTransforms_data();
    void rhiPixelSamplingTracksSplitPaperAndLiveTransforms();
    void screenPixelSamplingRespectsOffscreenLayerCoordinates();
    void sameTierExactTilesKeepPreviousPixelsUntilReplacement();
    void surfacePlansSeparateExactDensityFromQuarterOctaveCacheKeys();
    void surfaceDensityPlansKeepTheResidentBudgetAndReportRejection();
    void densityGridMatchesThePreMigrationNativeRequests();
    void deepZoomRefinesVisibleTilesWithoutSeamsAndSharesTheCacheBudget();
    void contentsLinksNavigateWhileChapterReferencesKeepTheirLocalPreviews();
    void singleAndTwoAuthorNamesOpenReferenceTextOnTheFirstClick();

    void referencesFiguresAndSectionsUseRealAsynchronousPreviews();
    void resizingEditablePdfTextKeepsItsFontSizeAndReflowsTheWords();
    void contentCornersResizeOneSharedRevisionAndSave_data();
    void contentCornersResizeOneSharedRevisionAndSave();
    void contentCornerCancelRejectsLateReleases_data();
    void contentCornerCancelRejectsLateReleases();
    void contentGuideCacheRejectsDenseTargetsAndClearsOnNavigation();
    void contentObjectMoveRejectsStaleGesturesBeforeLateRelease_data();
    void contentObjectMoveRejectsStaleGesturesBeforeLateRelease();
    void contentDragAlignmentGuidesSnapAndKeepOneSharedUndo_data();
    void contentDragAlignmentGuidesSnapAndKeepOneSharedUndo();

    void objectDragRendersPixelsOnceAndKeepsTheSharedTransform();
    void objectDragCancelsOnNavigationModeReaderAndLateResults_data();
    void objectDragCancelsOnNavigationModeReaderAndLateResults();
    void failedObjectMoveReleasesItsPreviewWithoutChangingThePdf();
    void objectDragPublishesBothTexturesOrKeepsTheOriginalPage();
    void objectDragBridgeKeepsRotatedWorkingRevisionsAfterUndo();
    void objectDragBridgeUsesPinnedBytesAcrossAtomicReplacement();
    void selectedTextWaitsForACaretAndOnlySelectOffersHover();
    void textGeometryKeepsTheInspectorClosedUntilARecoverableFailure();
    void everyLyraRowExitClosesItsDrawerAndRetainsTheWorkspace();
    void fiveSecondaryRowsAndNativeContentEditingUseTheSharedTransaction();
    void reduceFileSizeSavesOnlyTheMeasuredCopy();
    void exportRowProvidesEightCommandsAndFreezesTheChosenDocument();
    void formValuesActionSavesWithVerifiedBackupAndKeepsTheReaderUsable();
    void formReplacementConfirmationRejectsAReopenedReader();
    void contentEditorReflowsIndentedParagraphs();
    void longContentDraftsStayScrollableAndGeometryFieldsKeepTheirIdentity();
    void percentageImageCropUsesTheSharedRevisionUndoAndSave();
    void largeBitmapPreviewHonorsSizeAndBudgetAndRetiresWithTheReader();
    void graphicContentPreviewUsesTheWorkingSourceAndReleasesHiddenPixels();
    void failedAndLateContentDraftsPreventUnintendedModeOrTabChanges();
    void nativeRedactionAsksBeforeRemovingAnEntirePageTextLayer();
    void dateFormatsUseNativeLocaleStylesWithoutChangingTheCivilDay();
    void datePicturesRotateClockwiseAndKeepTransparentSamples();
    void rotatedDatesUseOneImageMarkAndSurvivePdfSave();
    void annotateRowKeepsThreeGroupsAndPlacesArtworkWithoutOpeningFillAndSign();
    void ordinaryTextBoxesEditInlineAndCancelWithoutDeletingTheExistingMark();
    void savedFreeTextIsAdoptedForInlineEditingAndKeepsItsIdentityOnSave();
    void nativeUndoAfterCancellingAnAdoptedTextEditLeavesAnIdleTransactionClean();
    void unrotatedDateStartsAnInlineEditorAndSelectsTheWholeDate();
    void inlineDateEscapeCancelsAllDurableFlushesAndTabSwitchCommitsTheLastText();
    void inlineDatePreservesTheDraftWhenItsCacheChangedOutsideTheApp();
    void inlineDateSaveAndCloseDrainsThePendingTextSession();
    void lateDatePlacementDoesNotOpenAnEditorAfterChangingToolRowsOrReaders();
    void inlineDateKeepsFocusAndSelectionWhenPageRowsAreRebuilt();
    void dateFormatInspectorPlacesEditableTextAndRejectsAReopenedDocument();
    void fillAndSignUsesSevenToolsAndVectorCheckmarks();
    void xfaWriteControlsStayReadOnlyAndLocalBookmarksRemainUsable();
    void cachedDraftCloseSavesOnlyTheChosenBackgroundTab();
    void discardCloseKeepsOpaqueRecordsAndPreservesDraftsOnMetadataFailure();
    void closeReviewAndFailedOrStaleSavesKeepTheDocumentOpen();
    void signedCloseCopyCancellationAndSuccessProtectTheOriginal();
    void quitCollectsEveryWindowBeforeCancelOrDiscard();
    void quitCollectsIndependentDocumentSurfacesInTheSameWindow();
    void quitSavesInactiveTabsAndCollectsAllCopyDestinationsBeforeWriting();
    void quitDiscardFailureKeepsEveryDocumentDraftAndRecoveryBytes();
    void quitLateDraftCancelsTheExactCommittedBatchAndPreservesRecovery();
    void quitNewWorkspaceDuringRecordingCancelsWithoutClosingReaders();
    void quitPreflightsDraftsAndReportsPartialSuccessWithoutClosingWindows();
    void quitResolutionAndCrashRecoverySurviveARealProcessBoundary();
    void quitRejectsAmbiguousDuplicateSourcesAndReopenedReaderHandles();
    void quitKeepsLateNotesWhenACopyCompletes();
    void quitApplicationEventsUseTheFocusedReadersOwner();
    void quitWaitsForTheLastCopyPanelBeforeWritingAnyPdf();
    void windowCloseReviewsEachDirtyTabAndCancelKeepsTheRemainder();
    void externalPdfCleanReloadAndObservationKeepTheReaderIdleAndPositioned();
    void externalPdfDirtyReloadCancelsAndPreservesFailedParsingBeforeDiscard();
    void externalPdfSaveCurrentVersionCombinesFormsMarksAndPageRevisions_data();
    void externalPdfSaveCurrentVersionCombinesFormsMarksAndPageRevisions();
    void externalPdfSaveDialogCancellationAndLateFormInputKeepTheOpenedVersion();
    void unifiedSaveCombinesTheActiveRevisionAndDraftsAndReopensRenderedContent();
    void recoveredPageSessionsRestoreLocationAndDiscardBeforeTabClosure();
    void tabsRetainDocumentsAndSharedSearchAndMarksWork();
};
