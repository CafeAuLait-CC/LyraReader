#pragma once
#include "lyra_reader_desktop.h"
#include "RasterJobs.h"
#include "OutlineSidebarModel.h"
#include <QRectF>
#include <QImage>
#include <QObject>
#include <QColor>
#include <QSet>
#include <QTimer>
#include <optional>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <memory>
#include <atomic>
class CommandQueue;
class NativeRasterSource;
class ReadingTermController;
struct TileSpec {
    QString key;
    int page=0,level=0,column=0,row=0;
    double scale=1;
    QRectF target,render;
    bool screenText=false;
};

struct TilePlanResult {QList<TileSpec> tiles;bool accepted=false;};

// One controller per tab or immutable preview; windows retain independent reader state.
class ReaderController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList pages READ pages NOTIFY documentChanged)
    Q_PROPERTY(double zoomPresetInset READ zoomPresetInset CONSTANT)
    Q_PROPERTY(QVariantMap fitPresentation READ fitPresentation NOTIFY fitPresentationChanged)
    Q_PROPERTY(QVariantList layoutRows READ layoutRows NOTIFY documentChanged)
    Q_PROPERTY(QVariantMap layoutConfiguration READ layoutConfiguration NOTIFY documentChanged)
    Q_PROPERTY(int pageCount READ pageCount NOTIFY documentChanged)
    Q_PROPERTY(double documentWidth READ documentWidth NOTIFY documentChanged)
    Q_PROPERTY(double documentHeight READ documentHeight NOTIFY documentChanged)
    Q_PROPERTY(QUrl latestBackupUrl READ latestBackupUrl NOTIFY latestBackupChanged)
    Q_PROPERTY(QUrl fileUrl READ fileUrl NOTIFY documentChanged)
    Q_PROPERTY(QVariantMap aiState READ aiState NOTIFY aiStateChanged)
    Q_PROPERTY(QString aiPreviewRevision READ aiPreviewRevision NOTIFY aiStateChanged)
    Q_PROPERTY(QString aiPreviewNoteId READ aiPreviewNoteId NOTIFY aiStateChanged)
    Q_PROPERTY(QObject *readingTerm READ readingTerm CONSTANT)
    Q_PROPERTY(bool chatDraftPending READ chatDraftPending NOTIFY aiStateChanged)
    Q_PROPERTY(bool chatDraftSaving READ chatDraftSaving NOTIFY aiStateChanged)
    Q_PROPERTY(bool documentRevisionPending READ documentRevisionPending NOTIFY commandsChanged)
    Q_PROPERTY(QVariantMap summaryCatalog READ summaryCatalog NOTIFY summaryCatalogChanged)
    Q_PROPERTY(QVariantMap summaryUnitContext READ summaryUnitContext NOTIFY summaryCatalogChanged)
    Q_PROPERTY(QVariantMap documentReading READ documentReading NOTIFY documentReadingChanged)
    Q_PROPERTY(QVariantList translationOverlays READ translationOverlays NOTIFY translationOverlaysChanged)
    Q_PROPERTY(QVariantMap translationState READ translationState NOTIFY translationsChanged)
    Q_PROPERTY(QStringList translationCancellingRows READ translationCancellingRows NOTIFY translationsChanged)
    Q_PROPERTY(QVariantMap aiRegion READ aiRegion NOTIFY aiRegionChanged)
    Q_PROPERTY(QVariantList aiRegionPreviousTurns READ aiRegionPreviousTurns NOTIFY aiRegionPreviousTurnsChanged)
    Q_PROPERTY(QVariantMap aiRegionPaper READ aiRegionPaper NOTIFY aiRegionPaperChanged)
    Q_PROPERTY(QVariantMap regionNoteDraft READ regionNoteDraft NOTIFY regionNoteDraftChanged)
    Q_PROPERTY(QVariantMap readingNoteDraft READ readingNoteDraft NOTIFY regionNoteDraftChanged)
    Q_PROPERTY(bool readingNoteAutomatic READ readingNoteAutomatic NOTIFY regionNoteDraftChanged)
    Q_PROPERTY(bool readingNoteSaving READ readingNoteSaving NOTIFY regionNoteDraftChanged)
    Q_PROPERTY(QString readingNoteSaveError READ readingNoteSaveError NOTIFY regionNoteDraftChanged)
    Q_PROPERTY(bool hasUnsavedReadingNotes READ hasUnsavedReadingNotes NOTIFY regionNoteDraftChanged)
    Q_PROPERTY(bool regionPersistencePending READ regionPersistencePending NOTIFY regionNoteDraftChanged)
    Q_PROPERTY(QString regionPersistenceError READ regionPersistenceError NOTIFY regionNoteDraftChanged)
    Q_PROPERTY(QVariantMap regionHistory READ regionHistory NOTIFY regionHistoryChanged)
    Q_PROPERTY(QString readingNotesSyncWarning READ readingNotesSyncWarning NOTIFY regionNoteDraftChanged)
    Q_PROPERTY(QUrl aiRegionImage READ aiRegionImage NOTIFY aiRegionImageChanged)
    Q_PROPERTY(QVariantMap editDrafts READ editDrafts NOTIFY editDraftsChanged)
    Q_PROPERTY(bool hasEditDrafts READ hasEditDrafts NOTIFY editDraftsChanged)
    Q_PROPERTY(QVariantMap noteDrafts READ noteDrafts NOTIFY noteDraftsChanged)
    Q_PROPERTY(bool hasUnsavedChanges READ hasUnsavedChanges NOTIFY unsavedChangesChanged)
    Q_PROPERTY(qulonglong editRevision READ editRevision NOTIFY commandsChanged)
    Q_PROPERTY(qulonglong documentGeneration READ documentGeneration NOTIFY documentChanged)
    Q_PROPERTY(QVariantMap summaryBatchState READ summaryBatchState NOTIFY aiStateChanged)
    Q_PROPERTY(QVariantMap data READ data NOTIFY dataChanged)
    Q_PROPERTY(QAbstractItemModel *outlineModel READ outlineModel CONSTANT)
    Q_PROPERTY(QVariantMap metadataDraft READ metadataDraft WRITE setMetadataDraft NOTIFY metadataDraftChanged)
    Q_PROPERTY(QVariantMap documentPropertiesDraft READ documentPropertiesDraft WRITE setDocumentPropertiesDraft NOTIFY documentPropertiesDraftChanged)
    Q_PROPERTY(QVariantMap annotationPassages READ annotationPassages NOTIFY annotationPassagesChanged)
    Q_PROPERTY(QVariantMap documentSelection READ documentSelection NOTIFY documentSelectionChanged)
    Q_PROPERTY(QVariantMap textPages READ textPages NOTIFY textPagesChanged)
    Q_PROPERTY(int pendingCommands READ pendingCommands NOTIFY commandsChanged)
    Q_PROPERTY(QString title READ title NOTIFY documentChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(bool externalChangePending READ externalChangePending NOTIFY externalChangePendingChanged)
    Q_PROPERTY(bool snapshotReadOnly READ snapshotReadOnly NOTIFY documentChanged)
    Q_PROPERTY(bool passwordRequired READ passwordRequired NOTIFY passwordRequiredChanged)
    Q_PROPERTY(bool wrongPassword READ wrongPassword NOTIFY passwordRequiredChanged)
    Q_PROPERTY(qulonglong completedRasters READ completedRasters NOTIFY statisticsChanged)
    Q_PROPERTY(qulonglong discardedRasters READ discardedRasters NOTIFY statisticsChanged)
    Q_PROPERTY(int pendingRasters READ pendingRasters NOTIFY statisticsChanged)
public:
    explicit ReaderController(QObject *parent = nullptr);
    ~ReaderController() override;
    QVariantList pages() const { return m_pages; }
    double zoomPresetInset() const { return lyra_reader_desktop_zoom_preset_inset_pt(); }
    QVariantMap fitPresentation() const { return m_fitPresentation; }
    QVariantList layoutRows() const { return m_layoutRows; }
    QVariantMap layoutConfiguration() const { return m_layoutConfiguration; }
    int pageCount() const { return int(m_pages.size()); }
    double documentWidth() const { return m_documentWidth; }
    double documentHeight() const { return m_documentHeight; }
    QUrl latestBackupUrl() const { return m_latestBackupUrl; }
    QUrl fileUrl() const { return m_lastUrl; }
    QVariantList translationOverlays()const;
    QVariantMap translationState()const{return m_translationState;}
    enum TranslationSelectionAction { NoTranslationAction, ShowTranslationOriginal, ShowCachedTranslation, CancelSelectionTranslation, RetrySelectionTranslation, PrepareSelectionTranslation };
    Q_ENUM(TranslationSelectionAction)
    Q_INVOKABLE QVariantMap translationSelectionAction(int page,int start,int end,const QString &language,const QString &model)const;
    Q_INVOKABLE bool setTranslationOriginal(const QStringList &ids,bool original,qulonglong generation);
    Q_INVOKABLE bool prepareInplaceTranslation(const QVariantMap &request);
    Q_INVOKABLE bool prepareInplaceTranslationRetry(const QVariantMap &request,const QStringList &ids);
    Q_INVOKABLE void inspectTranslations(int page);
    Q_INVOKABLE void toggleTranslation(const QString &id);
    Q_INVOKABLE bool cancelTranslation(const QString &id);
    QStringList translationCancellingRows()const{return m_translationRowsCancelling.values();}
    QVariantMap aiState()const{return m_aiState;}
    // Transient UI ownership is separate from user-authored AI state and tab-transfer drafts.
    QString aiPreviewRevision()const{return QString::number(m_aiPreviewEpoch);}
    QString aiPreviewNoteId()const{return m_aiPreviewNoteId;}
    bool hasAiUserState() const;
    QObject *readingTerm()const;
    Q_INVOKABLE bool startAiTerm(const QString &key,const QVariantMap &expectedPlan);
    QVariantMap summaryCatalog()const{return m_summaryCatalog;}
    Q_INVOKABLE void setSummaryExpanded(bool expanded);
    Q_INVOKABLE void loadSummaryCatalog(const QString &layer,int offset=0);
    Q_INVOKABLE void inspectSummaryUnit(const QString &id);
    Q_INVOKABLE void openCachedSummary(const QString &id,const QString &model);
    QVariantMap summaryUnitContext()const{return m_summaryUnitContext;}
    Q_INVOKABLE void prepareSummaryUnit(const QString &id,const QVariantMap &settings);
    Q_INVOKABLE void clearSummaryUnit();
    Q_INVOKABLE bool setSummaryLanguageDraft(const QString &language,qulonglong expectedGeneration);
    Q_INVOKABLE bool applySummaryLanguage(qulonglong expectedGeneration);
    QVariantMap summaryBatchState()const{return m_summaryBatchState;}
    Q_INVOKABLE bool prepareSummaryBatch(const QString &layer,int offset,const QVariantMap &settings,qulonglong expectedGeneration,int index=-1);
    Q_INVOKABLE void clearSummaryBatchView();
    QVariantMap documentReading()const{auto state=m_documentReading;state.insert(QStringLiteral("choice_pending"),m_readingChoicePending);return state;}
    Q_INVOKABLE void prepareDocumentReading(const QVariantMap &request);
    Q_INVOKABLE bool startDocumentReading(const QString &key,const QVariantMap &plan,const QString &token);
    Q_INVOKABLE void stopDocumentReading();
    Q_INVOKABLE void skipDocumentReading();
    Q_PROPERTY(QString documentReadingRevision READ documentReadingRevision NOTIFY documentReadingChanged)
    QString documentReadingRevision() const { return QString::number(m_readingRevision); }
    Q_INVOKABLE void invalidateDocumentReadingPreview();
    Q_INVOKABLE void dismissDocumentReadingChoice();
    QVariantMap aiRegion()const{return m_aiRegion;}
    QVariantList aiRegionPreviousTurns()const{return m_aiRegionPreviousTurns;}
    QVariantMap aiRegionPaper()const{return m_aiRegionPaper;}
    Q_INVOKABLE void configureAiRegionPaper(const QString &mode,double pageGap,double cardGap);
    Q_INVOKABLE void clearAiRegionPaper();
    Q_INVOKABLE double unshiftedPaperScroll(double displayY,double reveal=1.0) const;
    Q_INVOKABLE double shiftedPaperScroll(double sourceY,double reveal=1.0) const;
    QVariantMap regionNoteDraft()const{return m_regionNoteDraft;}
    QVariantMap readingNoteDraft()const{return m_readingNoteDraft;}
    bool readingNoteAutomatic()const{return m_readingNoteAutomatic;}
    bool readingNoteSaving()const{return m_readingNoteSaveId!=0;}
    QString readingNoteSaveError()const{return m_readingNoteSaveError;}
    bool hasUnsavedReadingNotes()const{return !m_readingNoteDraft.isEmpty() || !m_regionNoteDraft.isEmpty() || !m_regionSaveError.isEmpty() || regionNeedsSave() || m_aiRegionSaveId || regionRequestRunning();}
    bool regionPersistencePending()const;
    QString regionPersistenceError()const{return m_regionSaveError;}
    Q_INVOKABLE void flushAiRegionNote(bool stopResponse=true);
    Q_INVOKABLE QVariantMap regionDiscardContext()const;
    Q_INVOKABLE bool discardAiRegionChanges(const QVariantMap &expected);
    Q_INVOKABLE bool setRegionNoteDraft(const QString &id,const QString &text);
    Q_INVOKABLE void discardRegionNoteDraft();
    Q_INVOKABLE quint64 saveRegionNoteDraft();
    Q_INVOKABLE bool setReadingNoteDraft(const QVariantMap &draft);
    Q_INVOKABLE bool setReadingNoteThoughts(const QString &id,const QString &modified,const QString &text);
    Q_INVOKABLE QString nativeReadingEditorText(const QString &text)const;
    Q_INVOKABLE void pauseReadingNoteAutosave();
    Q_INVOKABLE void flushReadingNoteThoughts();
    Q_INVOKABLE void discardReadingNoteDraft();
    Q_INVOKABLE quint64 saveReadingNoteDraft();
    Q_INVOKABLE bool isSavingRegionNote()const{return m_regionNoteSaveId!=0;}
    QVariantMap regionHistory()const{return m_regionHistory;}
    QString readingNotesSyncWarning()const{return m_readingSyncWarning;}
    Q_INVOKABLE bool requestReadingNotesSync();
    Q_INVOKABLE quint64 saveAiRegionNote();
    Q_INVOKABLE quint64 reopenAiRegion(const QString &id,const QString &revision);
    QUrl aiRegionImage()const{return m_aiRegionImage;}
    Q_INVOKABLE bool captureAiRegion(int page,const QVariantMap &rect,double zoom);
    Q_INVOKABLE void cancelAiRegionCapture();
    Q_INVOKABLE void clearAiRegion();
    Q_INVOKABLE void setAiRegionQuestion(const QString &text);
    Q_INVOKABLE void prepareAiRegion(const QVariantMap &settings,bool knowledgeNote=false);
    Q_INVOKABLE bool saveGeneratedRegionNote();
    Q_INVOKABLE void dismissGeneratedRegionNote();
    Q_INVOKABLE void prepareAi(const QVariantMap &request,const QVariantMap &unit={},const QVariantMap &reading={});
    Q_INVOKABLE void prepareDocumentSummary(const QVariantMap &request,const QVariantMap &reading);
    Q_INVOKABLE bool ownsDocumentSummary(const QVariantMap &plan)const;
    Q_INVOKABLE void cancelDocumentSummaryReview(const QVariantMap &plan={});
    Q_INVOKABLE bool startAi(const QString &key,const QVariantMap &expectedPlan);
    bool startChatGptRequest(const QString &account,const QString &token,const QVariantMap &plan,const QString &readingToken);
    Q_INVOKABLE void cancelAi();
    Q_INVOKABLE void setAiInput(const QString &key,const QVariant &value);
    void setDefaultAiOutputLanguage(const QString &language);
    Q_INVOKABLE void invalidateAiPlan();
    Q_INVOKABLE void clearAiChat();
    Q_INVOKABLE void newAiChat();
    Q_INVOKABLE bool reopenAiChat(const QString &id);
    Q_INVOKABLE void flushAiChatDraft(bool stopResponse=false);
    Q_INVOKABLE void discardAiChatDraft();
    bool chatDraftPending()const;
    bool chatDraftSaving()const;
    bool documentRevisionPending()const{return m_revisionCommands>0;}
    QVariantMap editDrafts()const{return m_editDrafts;}
    bool hasEditDrafts()const{return !m_editDrafts.isEmpty();}
    Q_INVOKABLE void setEditDraft(const QString &key,const QVariant &value);
    QVariantMap noteDrafts()const{return m_noteDrafts;}
    bool hasUnsavedChanges()const;
    qulonglong editRevision()const{return m_mutationSequence;}
    qulonglong documentGeneration()const{return m_generation;}
    QAbstractItemModel *outlineModel(){return &m_outlineModel;}
    Q_INVOKABLE void setNoteDraft(const QString &id,const QString &text){m_noteDrafts.insert(id,text);emit noteDraftsChanged();}
    Q_INVOKABLE void clearNoteDraft(const QString &id){if(m_noteDrafts.remove(id))emit noteDraftsChanged();}
    QVariantMap data() const { return m_data; }
    // Panel corrections stay with the reader without becoming PDF edits.
    QVariantMap metadataDraft() const { return m_metadataDraft; }
    void setMetadataDraft(const QVariantMap &draft) {if(m_metadataDraft!=draft){m_metadataDraft=draft;emit metadataDraftChanged();}}
    QVariantMap documentPropertiesDraft() const { return m_documentPropertiesDraft; }
    void setDocumentPropertiesDraft(const QVariantMap &draft) {if(m_documentPropertiesDraft!=draft){m_documentPropertiesDraft=draft;emit documentPropertiesDraftChanged();}}
    QVariantMap annotationPassages()const;
    Q_INVOKABLE QString annotationPassageInputKey(const QVariantList &entries)const;
    Q_INVOKABLE void requestAnnotationPassages(int page,const QVariantList &entries);
    QVariantMap textPages() const { return m_textPages; }
    int pendingCommands() const { return m_pendingCommands; }
    QString title() const { return m_title; }
    QString error() const { return m_error; }
    bool loading() const { return m_loading; }
    bool externalChangePending() const { return m_externalChangePending; }
    bool snapshotReadOnly()const{return m_snapshotMode;}
    bool openSnapshot(const std::shared_ptr<NativeRasterSource> &source,const QUrl &identity,const QString &title);
    Q_INVOKABLE void closeSnapshot();
    std::shared_ptr<NativeRasterSource> renderSource()const{return m_source;}
    bool passwordRequired() const { return m_passwordRequired; }
    bool wrongPassword() const { return m_wrongPassword; }
    qulonglong completedRasters() const { return m_completed; }
    qulonglong tilePlanBatches()const{return m_tilePlanBatches;}
    qulonglong discardedRasters() const { return m_discarded; }
    int pendingRasters() const { return int(m_requests.size()+m_activeRasters.size()); }
    Q_INVOKABLE void openFile(const QUrl &url, const QString &password = {});
    Q_INVOKABLE bool retryPassword(const QString &password,qulonglong generation);
    Q_INVOKABLE bool cancelPasswordOpen(qulonglong generation);
    Q_INVOKABLE void dismissError();
    Q_INVOKABLE bool checkExternalDocument(bool force=false);
    Q_INVOKABLE quint64 submit(const QString &operation, const QVariantMap &arguments = {});
    QVariantMap documentSelection() const {return m_selectionState;}
    Q_INVOKABLE quint64 requestDocumentSelection(int anchorPage,int anchorIndex,int endPage,int endIndex);
    Q_INVOKABLE void clearDocumentSelection();
    Q_INVOKABLE QVariantMap selectionHit(int page,double x,double y,bool extending=false,bool word=false) const;
    Q_INVOKABLE void requestText(int page);
    Q_INVOKABLE quint64 requestNoteMarkers(int page, const QVariantList &entries);
    Q_INVOKABLE QVariantMap selectionText(int page,int start,int end) const;
    Q_INVOKABLE QVariantList selectionRects(int page,int start,int end);
    Q_INVOKABLE QVariantMap normalizedCopiedText(const QString &text) const;
    Q_INVOKABLE QVariantMap updatePageSelection(const QVariantList &selected,const QVariant &anchor,double page,int intent) const;
    Q_INVOKABLE qint64 pageSelectionEditAnchor(const QVariantList &selected) const;
    Q_INVOKABLE QVariantList aiMathMarkup(const QString &text) const;
    Q_INVOKABLE void setLayout(const QString &mode, double gap);
    Q_INVOKABLE double zoomOffset(double offset, double anchor, double oldZoom, double newZoom) const;
    Q_INVOKABLE uint fitPercent(bool fitPage,double pageWidth,double pageHeight,double viewportWidth,double viewportHeight,double calibration) const;
    Q_INVOKABLE uint viewportFitPercent(uint currentPercent,double pageWidth,double pageHeight,double viewportWidth,double viewportHeight,double calibration) const;
    Q_INVOKABLE bool configureFitPageSpacing(double pageHeight,double viewportHeight,double zoom,double preferredGap);
    Q_INVOKABLE void clearFitPageSpacing();
    Q_INVOKABLE double clampScroll(double offset,double contentHeight,double viewportHeight) const;
    Q_INVOKABLE void cancelIndexQueries();
    Q_INVOKABLE QVariantMap signatureImage(const QUrl &url) const;
    Q_INVOKABLE QColor paperBackground(const QString &appearance) const;
    Q_INVOKABLE QStringList signatureFonts() const;
    Q_INVOKABLE QVariantMap typedSignatureImage(const QString &name,const QString &family) const;
    Q_INVOKABLE QVariantMap formattedDate(const QString &style,const QString &isoDay = {},const QString &localeName = {}) const;
    Q_INVOKABLE QString trimBookmarkEditorText(const QString &text) const { return text.trimmed(); }
    Q_INVOKABLE QVariantMap formattedAnnotationDate(double referenceSeconds,const QString &localeName={})const;
    Q_INVOKABLE QVariantMap datePicture(const QString &text,int clockwiseDegrees) const;
    Q_INVOKABLE QUrl contentPreviewUrl(int page,const QString &target,const QString &revision,
                                      double width,double height,double deviceScale);
    std::shared_ptr<LyraReaderDesktopDocument> documentHandle()const{return m_document;}
    void requestPage(int page, double scale,bool embedded=false);
    void requestPageForConsumer(quintptr consumer,int page,double scale,bool embedded=false,bool screenText=false);
    void clearRasterDemand(quintptr consumer);
    QImage cachedPage(int page, double scale,bool embedded=false,bool screenText=false) const;
    QImage cachedBackdrop(int page,bool embedded=false)const;
    QList<TileSpec> requestTiles(quintptr consumer,int page,int level,const QRectF &visible,const QSet<QString> &retained);
    void clearTileDemand(quintptr consumer);
    QImage cachedTile(const QString &key)const;
    TilePlanResult requestTilesForSurface(quintptr consumer,int page,double requiredScale,qint64 residentBytes,const QRectF &visible,const QSet<QString> &retained,bool screenText=false);
    static int cpuCacheKiB();
    static QString rasterKey(int page, double scale,bool embedded=false,bool screenText=false);
signals:
    void externalChangePendingChanged();
    void externalDocumentChecked(const QVariantMap &result,const QString &error,bool manual);
    void annotationPassagesChanged();
    void translationsChanged();
    void translationOverlaysChanged();
    void latestBackupChanged();
    void documentChanged();
    void fitPresentationChanged();
    void documentReset();
    void revisionAboutToChange(bool preserveViewport);
    // A verified in-place save/replace changed the engine DocumentId. The argument is the
    // previous `document_identity` map, so the window can carry the live reading position.
    void documentIdentityReplaced(const QVariantMap &previousIdentity);
    void loadingChanged();
    void errorChanged();
    void passwordRequiredChanged();
    void passwordOpenCancelled();
    void statisticsChanged();
    void pageReady(int page, double scale);
    void tileReady(int page);
    void rasterFailed(int page);
    void rasterPressure(int page);
    void openFinished(bool success);
    void commandFinished(quint64 id, const QString &operation, const QVariant &result, const QString &error);
    void dataChanged();
    void metadataDraftChanged();
    void documentPropertiesDraftChanged();
    void noteDraftsChanged();
    void unsavedChangesChanged();
    void editDraftsChanged();
    void aiStateChanged();
    void summaryCatalogChanged();
    void summaryHistoryChanged();
    void documentReadingChanged();
    void aiRegionChanged();
    void aiRegionPreviousTurnsChanged();
    void aiRegionPaperChanged();
    void aiRegionImageChanged();
    void regionHistoryChanged();
    void regionNoteDraftChanged();
    void readingNoteAutosaveFinished(const QString &noteId,const QVariantMap &note,const QString &error);
    void readingNotesSynced(const QVariantMap &result,const QString &error);
    void documentSelectionChanged();
    void textPagesChanged();
    void noteMarkersReady(quint64 request, int page, const QVariantList &markers, const QString &error);
    void commandsChanged();
private:
    void initDocumentSelection();
    void startDocumentSelection();
    void prepareSelectionMargins();
    bool m_selectionMarginsRunning=false;
    std::weak_ptr<NativeRasterSource> m_selectionMarginSource;
    QVariantMap m_selectionState,m_selectionWanted;
    quint64 m_selectionSequence=0;
    bool m_selectionRunning=false;
    std::shared_ptr<std::atomic_bool> m_selectionCancellation;
    void setExternalChangePending(bool pending);
    bool m_externalChangePending = false;
    bool m_externalChecking=false;
    void initPassages();
    void cachePassageFrame(int page,QVariantMap frame);
    void startPassageQuery(int page,const QVariantList &entries,const QByteArray &signature);
    QMap<int,QVariantMap> m_passageFrames;
    QHash<int,QByteArray> m_passageInputs;
    QMap<int,QVariantList> m_passageQueued;
    QList<int> m_passageQueueOrder,m_passageFrameOrder;
    QHash<int,qint64> m_passageFrameBytes;
    qint64 m_passageBytes=0;
    int m_passageRunning=0;
    TilePlanResult requestPlannedTiles(quintptr consumer,int page,const LyraReaderTilePlanRequest &density,const QRectF &visible,const QSet<QString> &retained,bool screenText=false);
    void setRasterSource(std::shared_ptr<NativeRasterSource> source);
    QString backdropKey(int page)const;
    QString m_contentSourceKey;
    struct Request { int page; double scale; QString key; bool embedded=false; bool tile=false; QRectF region; int priority=0; bool screenText=false; };
    quint64 submitSnapshot(quint64 id,const QString &operation,const QVariantMap &arguments);
    void initAi();
    void initSummaryCatalog();
    void resetSummaryCatalog();
    bool hasSummaryLanguageContext(qulonglong expectedGeneration)const;
    void initTranslations();
    void resetTranslations(bool preserveViews=false);
    void rememberTranslationView(const QString &operation,const QVariantMap &report);
    void abandonTranslations();
    bool startInplaceTranslation(const QString &key,const QVariantMap &plan);
    void cancelInplaceTranslation();
    bool prepareInplaceTranslationImpl(const QVariantMap &request,const QStringList &retryIds);
    void applyTranslationFrame(const QVariantMap &frame);
    void acceptTranslationOverlay(const QVariantMap &target,const QString &id,const QString &text,const QString &language,const QString &model,const QString &viewKey,const QString &promptVersion,bool restoreView);
    void handleTranslationCommand(quint64 id,const QString &operation,const QVariant &result,const QString &error);
    using TranslationViewMode=QPair<QString,int>;
    QHash<QString,QSet<TranslationViewMode>> m_translationViews;
    QSet<TranslationViewMode> m_translationCarryModes;
    QStringList m_translationViewOrder;
    bool m_translationRestoreHistory=false;
    QVariantMap m_translationState;
    QMap<QString,QVariantMap> m_translationOverlays;
    QHash<quint64,int> m_translationInspections;
    QSet<int> m_translationInspectedPages;
    QString m_translationPreparedToken,m_translationActiveToken;
    bool m_translationActive=false;
    quint64 m_translationCancelId=0;
    struct TranslationRowCancellation {QString row,token;quint64 epoch;};
    QHash<quint64,TranslationRowCancellation> m_translationRowCancellations;
    QSet<QString> m_translationRowsCancelling;
    void initSummaryBatch();
    void resetSummaryBatch();
    void abandonSummaryBatch();
    bool startSummaryBatch(const QString &key,const QVariantMap &plan);
    void cancelSummaryBatch();
    void handleSummaryBatchCommand(quint64 id,const QString &operation,const QVariant &result,const QString &error);
    bool applySummaryBatchFrame(const QVariantMap &frame,bool fresh);
    QVariantMap m_summaryBatchState;
    QString m_summaryBatchPreparedToken,m_summaryBatchActiveToken;
    bool m_summaryBatchActive=false;
    quint64 m_summaryBatchCancelId=0;
    static constexpr qsizetype maximumAiCharacters=4*1024*1024;
    void handleSummaryCatalogCommand(quint64 id,const QString &operation,const QVariant &result,const QString &error);
    QVariantMap m_summaryCatalog,m_summaryUnitContext;
    quint64 m_summaryCatalogId=0,m_summaryInspectId=0,m_summaryCacheId=0,m_summaryActionEpoch=0;
    QString m_summaryExpectedId;
    void initRegionPersistence();
    void syncReadingNotesWhenIdle();
    QString readingNotesSyncSignature()const;
    quint64 m_readingSyncId=0;
    bool m_readingSyncWanted=false;
    QString m_readingSyncSignature,m_readingSyncInFlight,m_readingSyncWarning;
    void resetRegionPersistence();
    void resetAiRegion();
    void markRegionDirty(bool localInput=false);
    void scheduleRegionPersistence();
    void finishAiRegionSave(const QVariantMap &result,const QString &error);
    void resumeAiRegionPreview();
    void finishDeferredRegionAction();
    bool regionNeedsSave()const;
    bool regionRequestRunning()const;
    QVariantMap regionSnapshotResult()const;
    QTimer m_regionSaveTimer;
    quint64 m_regionRevision=0,m_regionSnapshotRevision=0;
    bool m_regionFlushRequested=false,m_regionCancelRequested=false,m_regionClearPending=false;
    QVariantMap m_pendingRegionCapture;
    void resetAi(bool preserveTranslationViews=false);
    void prepareAiImpl(const QVariantMap &request,const QVariantMap &unit,const QVariantMap &reading,bool ownedSummary);
    void retireDocumentSummaryReview();
    void abandonDocumentSummary();
    void initDocumentReading();
    void resetDocumentReading();
    void handleDocumentReadingCommand(quint64 id,const QString &operation,const QVariant &result,const QString &error);
    QTimer m_readingTimer;
    QVariantMap m_documentReading;
    bool m_readingChoiceShown=false,m_readingChoicePending=false;
    quint64 m_readingPreviewId=0,m_readingStartId=0,m_readingPollId=0,m_readingCancelId=0;
    void handleAiCommand(quint64 id,const QString &operation,const QVariant &result,const QString &error);
    void finishAiChat(const QString &state,const QString &noteSource={});
    void retainAiResult(const QString &state);
    QTimer m_aiTimer;
    QVariantMap m_aiState;
    QVariantMap m_aiDefaultInput;
    QString m_defaultAiOutputLanguage;
    bool m_aiOutputLanguageInitialized=false;
    QVariantMap initialAiLanguageInput() const;
    QVariantMap m_aiRegion;
    QVariantList m_aiRegionPreviousTurns;
    QVariantMap m_aiRegionPaper,m_aiRegionPaperSpec;
    QVariantMap m_layoutConfiguration;
    QVariantMap m_fitPresentation;
    double mapPaperScroll(double value,bool shifted,double reveal) const;
    quint64 m_aiRegionPaperEpoch=0;
    bool m_aiRegionPaperInFlight=false;
    std::shared_ptr<std::atomic_bool> m_aiRegionPaperCancel;
    void startAiRegionPaperPlan();
    QVariantMap m_regionHistory,m_regionNoteDraft,m_regionNoteSaveSnapshot;
    QVariantMap m_readingNoteDraft,m_readingNoteSaveSnapshot;
    bool canSetReadingNoteDraft(const QString &id)const;
    QTimer m_readingNoteSaveTimer;
    bool m_readingNoteAutomatic=false,m_readingNoteSaveAutomatic=false;
    QString m_readingNoteSaveError;
    quint64 m_readingNoteSaveId=0;
    QString m_regionSaveError;
    quint64 m_regionNoteSaveId=0;
    quint64 m_generatedRegionNoteSaveId=0;
    quint64 m_aiRegionSaveId=0;
    quint64 m_aiRegionRestoreId=0,m_aiRegionRestoreEpoch=0,m_regionContinuationEpoch=0;
    QVariantMap m_regionContinuationSettings;
    QString m_regionContinuationQuestion;
    bool m_regionContinuationPending=false;
    QUrl m_aiRegionImage;
    quint64 m_aiRegionEpoch=0;
    RasterJobs::Handle m_aiRegionJob;
    QString m_aiSummaryPreviewUnitId,m_aiSummaryPreviewLanguage;
    bool startAiWithCredential(const QString &key,const QVariantMap &expectedPlan);
    bool startDocumentReadingWithCredential(const QString &key,const QVariantMap &plan,const QString &token);
    quint64 m_readingRevision=0;
    quint64 m_aiPreviewEpoch=0,m_aiActivePreviewEpoch=0;
    QString m_aiPreviewNoteId;
    quint64 m_aiPreviewId=0,m_aiStartId=0,m_aiPollId=0,m_aiPlanGeneration=0;
    QString m_aiSummaryOwner;
    quint64 m_aiSummaryCancelId=0;
    quint64 m_aiChatLoadId=0,m_aiChatLoadEpoch=0;
    quint64 m_chatDraftSaveId=0;
    QTimer m_chatDraftTimer;
    QString m_savedChatDraft,m_chatDraftSnapshot;
    // An empty value opens a new chat. A missing value means no delayed transition.
    std::optional<QString> m_afterChatDraft;
    struct ChatDeferredCommand {
        quint64 id;
        quint64 generation;
        quint64 mutation;
        QString operation;
        QVariantMap arguments;
    };
    std::optional<ChatDeferredCommand> m_chatDeferredCommand;
    int m_revisionCommands=0;
    void resetAiChat();
    QString chatDraft()const;
    void setChatDraft(const QString &draft);
    QString ensureChatSession();
    void finishChatDraftSave(const QVariantMap &result,const QString &error);
    void finishChatTransition();
    void finishChatDeferredCommand(const QString &draftError);
    quint64 submitWithId(quint64 id,const QString &operation,const QVariantMap &arguments);
    void enqueue(const Request &request);
    void requestPageInternal(int page,double scale,bool embedded,bool manual,bool screenText=false);
    void pruneTileRequests();
    void clearRasterCache(const QVariantMap &transfer={},const QVariantMap &next={});
    QString thumbnailPreviewKey(int page) const;
    void startNextRaster();
    void setError(const QString &error);
    std::shared_ptr<LyraReaderDesktopDocument> m_document;
    std::unique_ptr<ReadingTermController> m_readingTerm;
    std::shared_ptr<NativeRasterSource> m_source;
    std::shared_ptr<std::atomic_bool> m_indexCancellation=std::make_shared<std::atomic_bool>(false);
    QString m_cachePrefix;
    QString m_rasterRevision;
    QHash<quintptr,QSet<QString>> m_tileDemand;
    QHash<quintptr,QString> m_pageDemand;
    QSet<QString> m_manualDemand;
    struct ActiveRaster { QString key; bool tile; RasterJobs::Handle ticket; };
    QList<ActiveRaster> m_activeRasters;
    QUrl m_lastUrl;
    QUrl m_latestBackupUrl;
    QVariantList m_pages;
    QVariantList m_layoutRows;
    double m_documentWidth = 0;
    double m_documentHeight = 0;
    OutlineSidebarModel m_outlineModel{this};
    QVariantMap m_data, m_textPages, m_noteDrafts, m_editDrafts, m_metadataDraft, m_documentPropertiesDraft;
    QSet<int> m_textPending;
    int m_pendingCommands = 0;
    quint64 m_commandSequence = 0;
    quint64 m_mutationSequence = 0;
    QHash<QString,quint64> m_latestRead;
    std::shared_ptr<CommandQueue> m_mutations;
    QString m_title = QStringLiteral("LyraReader");
    QString m_error;
    bool m_loading = false;
    bool m_snapshotMode = false;
    bool m_passwordRequired = false;
    bool m_wrongPassword = false;
    bool m_rendering = false;
    bool m_rasterRetryQueued=false;
    quint64 m_generation = 0;
    qulonglong m_completed = 0, m_discarded = 0;
    qulonglong m_tilePlanBatches=0;
    // Whole pages and bounded tiles share the process-wide 96 MiB CPU LRU.
    QSet<QString> m_pending, m_failed;
    QList<Request> m_requests;
};
