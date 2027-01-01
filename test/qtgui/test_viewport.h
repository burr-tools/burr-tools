/* The 3D-view test classes (test_viewport.cpp), run by test_qtgui.cpp's
 * main(). In a header so moc sees them.
 */
#ifndef BTTEST_TEST_VIEWPORT_H
#define BTTEST_TEST_VIEWPORT_H

#include <QObject>

class TestViewportController : public QObject {
  Q_OBJECT
private slots:
  void framesFollowTheDisplayOptions();
  void slabAndDimOnlyWithTheEditorVisible();
  void displayOptionsPersist();
  void onlyEntitiesShowsTheShape();
  void aClickWithinTheSlopDoesNotNavigate();
  void dragsOrbitAndPanByMode();
  void theWheelZoomsAndHonoursReverseScroll();
  void theCubeDrivesTheCamera();
  void layerStepsClampAndFollowThePlane();
  void theVoxelStyleSettingRebuildsTheMesh();
  void aFrameReadsNoSettings();
};

class TestViewCubePaint : public QObject {
  Q_OBJECT
private slots:
  void drawsTheCubeAndHighlightsTheHoveredRegion();
  void showsTheArrowsOnlyFaceAligned();
  void theItemHasRoomForTheAxisLabelsAndHitsThroughIt();
};

/* Mouse and wheel input through the view cube and 3D view items, down to
 * the camera, with animations run on their real timer. */
class TestViewInput : public QObject {
  Q_OBJECT
private slots:
  void hoveringTheCubeHighlightsAndLeavingClears();
  void clickingAFaceTurnsTheViewThere();
  void aPressBesideTheCubeIsLeftToTheView();
  void draggingTheCubeOrbitsAndSnaps();
  void doubleClickingAFaceStraightensIt();
  void theViewOrbitsPansAndZooms();
  void aPressWithinTheSlopIsAClick();
  void aDragWhoseGrabIsTakenEndsThere();
  void homeAndFitRunToTheirEnd();
};

class TestRender : public QObject {
  Q_OBJECT
private slots:
  void rendersTheShapeOnTheCanvas();
  void lightingChangesTheShading();
  void darkThemeUsesTheDarkCanvas();
  void darkThemeRebuildsTheMeshInTheDarkPieceColours();
  void theSlabTintsItsLayer();
  void dimmingFadesTheOtherLayersInEveryStyle();
  void dimmingLeavesTheActiveLayerAsItIs();
  void everyGridTypeRenders();
  void orthographicDiffersFromPerspective();
  void theStlPreviewDrawsTheMeshAndItsInsides();
  void theSolversWireframeLooksTheSameShownThroughOrNot();
  void theFlatStyleOutlinesEveryVoxelFace();
  void translucencyBlendsInLinearLight();
  void variableVoxelsAreOneBodyShowingTheirNearestSurface();
  void variableVoxelEdgesAreEvenDashes();
  void hoveringTheGridDrawsTheGhost();
  void theTargetsOutgrowTheViewInSteps();
  void theTargetsMemoryStaysInBudget();
  void framesDoNotAllocatePerTriangle();
  void classicSeamsShowTheFarSide();
  void theShadersCarryEveryGraphicsApi();
  void theShaderStagesShareTheirUniformBlock();
};

/* The real 3D view item (VoxelViewport, a QQuickRhiItem) drawn by Qt Quick
 * through a QQuickRenderControl into the offscreen QRhi. */
class TestViewportItem : public QObject {
  Q_OBJECT
private slots:
  void redrawsAtTheFinalSizeAfterTheCardGrows();
  void drawsWithTheBestMultisamplingTheDeviceHas();
  void dimmingShowsInTheViewInEveryStyle();
  void theCardShowsItsCanvas();
  void hoverPicksAtMostOnceAFrame();
  void theFramesRepeatedHoverAsksTheKeyboard();
};

/* The pipeline caches of the main window and the offscreen renderer. */
class TestPipelineCache : public QObject {
  Q_OBJECT
private slots:
  void theFilesLiveBesideTheSettings();
  void aWindowLoadsOnlyACacheThatExists();
  void theOffscreenRendererKeepsItsCache();
  void theWindowWritesItsCacheAndTheNextStartLoadsIt();
};

#endif
