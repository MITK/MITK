/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackDisplay.h>

#include <mitkBaseRenderer.h>
#include <mitkImageGenerator.h>
#include <mitkRenderingTestHelper.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <cmath>
#include <memory>
#include <optional>

namespace
{
  constexpr int Width = 400;
  constexpr int Height = 300;

  void AssertRect(const QRect& expected, const std::optional<QRect>& actual)
  {
    CPPUNIT_ASSERT(actual.has_value());
    CPPUNIT_ASSERT_EQUAL(expected.left(), actual->left());
    CPPUNIT_ASSERT_EQUAL(expected.top(), actual->top());
    CPPUNIT_ASSERT_EQUAL(expected.width(), actual->width());
    CPPUNIT_ASSERT_EQUAL(expected.height(), actual->height());
  }

  /** The corners of a box reaching the given distance in mm from the point along both of the axial plane's axes. */
  std::vector<mitk::Point3D> BoxAround(const mitk::Point3D& point, double reach)
  {
    std::vector<mitk::Point3D> corners;
    for (unsigned int corner = 0; corner < 8; ++corner)
    {
      auto cornerPoint = point;
      cornerPoint[0] += 0 != (corner & 1u) ? reach : -reach;
      cornerPoint[1] += 0 != (corner & 2u) ? reach : -reach;
      cornerPoint[2] += 0 != (corner & 4u) ? 1.0 : -1.0;
      corners.push_back(cornerPoint);
    }
    return corners;
  }
}

/** The plate's placement in a 2D cell. The display test's MxN cells have
 *  size 0x0 under the minimal platform, so the projection is tested on a
 *  sized offscreen renderer instead. */
class mitkLongiTrackWindowAnchorTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackWindowAnchorTestSuite);
  MITK_TEST(PlaceBesideGoesRightOfTheAnchor);
  MITK_TEST(PlaceBesideFlipsLeftAtTheRightEdge);
  MITK_TEST(PlaceBesideStaysInsideVertically);
  MITK_TEST(PlaceBesideFailsWhereNeitherSideFits);
  MITK_TEST(PlaceBesideKeepsAPreferredLeft);
  MITK_TEST(AnchorOfThePlaneCentreIsTheWindowCentre);
  MITK_TEST(AnchorFollowsWorldAxesAndZoom);
  MITK_TEST(AnchorCountsTheDistanceFromThePlane);
  MITK_TEST(AnchorIsInLogicalPixels);
  MITK_TEST(ThreeDRendererHasNoAnchor);
  MITK_TEST(PlateGapIsTwelveMillimetresWithoutAMask);
  MITK_TEST(PlateGapKeepsTwelveMillimetresBesideASmallMask);
  MITK_TEST(PlateGapKeepsClearOfALargeMask);
  CPPUNIT_TEST_SUITE_END();

  std::unique_ptr<mitk::RenderingTestHelper> m_Helper;
  mitk::BaseRenderer* m_Renderer = nullptr;

public:
  void setUp() override
  {
    m_Helper = std::make_unique<mitk::RenderingTestHelper>(Width, Height);

    auto node = mitk::DataNode::New();
    node->SetData(mitk::ImageGenerator::GenerateGradientImage<short>(64, 48, 10, 1.0f, 1.0f, 3.0f));
    m_Helper->AddNodeToStorage(node);
    m_Helper->SetViewDirection(mitk::AnatomicalPlane::Axial);
    m_Helper->Render();

    m_Renderer = mitk::BaseRenderer::GetInstance(m_Helper->GetVtkRenderWindow());
  }

  /** On the shown plane; the plane geometry's centre lies half a slice above it. */
  mitk::Point3D PlaneCentre() const
  {
    const auto* plane = m_Renderer->GetCurrentWorldPlaneGeometry();
    return plane->ProjectPointOntoPlane(plane->GetCenter());
  }

  void tearDown() override
  {
    m_Renderer = nullptr;
    m_Helper.reset();
  }

  void PlaceBesideGoesRightOfTheAnchor()
  {
    AssertRect(QRect(130, 110, 120, 80), mitk::LongiTrack::PlaceBeside(QRect(0, 0, 400, 300), QPointF(100, 150), QSize(120, 80), 30));
  }

  void PlaceBesideFlipsLeftAtTheRightEdge()
  {
    AssertRect(QRect(200, 110, 120, 80), mitk::LongiTrack::PlaceBeside(QRect(0, 0, 400, 300), QPointF(350, 150), QSize(120, 80), 30));
  }

  void PlaceBesideStaysInsideVertically()
  {
    const QRect area(10, 20, 400, 300);
    const auto top = mitk::LongiTrack::PlaceBeside(area, QPointF(100, 25), QSize(120, 80), 30);
    const auto bottom = mitk::LongiTrack::PlaceBeside(area, QPointF(100, 315), QSize(120, 80), 30);

    CPPUNIT_ASSERT(top.has_value() && bottom.has_value());
    CPPUNIT_ASSERT_EQUAL(20, top->top());
    CPPUNIT_ASSERT_EQUAL(area.bottom(), bottom->bottom());
  }

  void PlaceBesideKeepsAPreferredLeft()
  {
    // A plate that stood left at a drag's start stays there while it fits.
    AssertRect(QRect(0, 110, 120, 80), mitk::LongiTrack::PlaceBeside(QRect(0, 0, 400, 300), QPointF(150, 150), QSize(120, 80), 30, true));
    AssertRect(QRect(130, 110, 120, 80), mitk::LongiTrack::PlaceBeside(QRect(0, 0, 400, 300), QPointF(100, 150), QSize(120, 80), 30, true));
  }

  void PlaceBesideFailsWhereNeitherSideFits()
  {
    CPPUNIT_ASSERT(!mitk::LongiTrack::PlaceBeside(QRect(0, 0, 200, 300), QPointF(100, 150), QSize(120, 80), 30).has_value());
    CPPUNIT_ASSERT(!mitk::LongiTrack::PlaceBeside(QRect(0, 0, 400, 60), QPointF(100, 30), QSize(120, 80), 30).has_value());
  }

  void AnchorOfThePlaneCentreIsTheWindowCentre()
  {
    const auto anchor = mitk::LongiTrack::GetWindowAnchor(m_Renderer, this->PlaneCentre(), 1.0);

    CPPUNIT_ASSERT(anchor.has_value());
    CPPUNIT_ASSERT_DOUBLES_EQUAL(Width / 2.0, anchor->Position.x(), 1.0);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(Height / 2.0, anchor->Position.y(), 1.0);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(0.0, anchor->PlaneDistance, 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(3.0, anchor->SliceThickness, 1e-6);
  }

  void AnchorFollowsWorldAxesAndZoom()
  {
    const auto centre = this->PlaneCentre();
    auto right = centre;
    right[0] += 10.0;
    auto back = centre;
    back[1] += 10.0;

    const auto atCentre = mitk::LongiTrack::GetWindowAnchor(m_Renderer, centre, 1.0);
    const auto atRight = mitk::LongiTrack::GetWindowAnchor(m_Renderer, right, 1.0);
    const auto atBack = mitk::LongiTrack::GetWindowAnchor(m_Renderer, back, 1.0);
    CPPUNIT_ASSERT(atCentre.has_value() && atRight.has_value() && atBack.has_value());

    // The 48 mm high plane is fitted into the 300 px high window.
    CPPUNIT_ASSERT(atCentre->PixelsPerMillimeter > 3.0 && atCentre->PixelsPerMillimeter < 300.0 / 48.0 + 0.1);

    const double tenMillimetres = 10.0 * atCentre->PixelsPerMillimeter;
    CPPUNIT_ASSERT_DOUBLES_EQUAL(atCentre->Position.x() + tenMillimetres, atRight->Position.x(), 1.0);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(atCentre->Position.y(), atRight->Position.y(), 1.0);

    // Axial views show posterior down, and Qt counts down from the top.
    CPPUNIT_ASSERT_DOUBLES_EQUAL(atCentre->Position.x(), atBack->Position.x(), 1.0);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(atCentre->Position.y() + tenMillimetres, atBack->Position.y(), 1.0);
  }

  void AnchorCountsTheDistanceFromThePlane()
  {
    const auto centre = this->PlaneCentre();
    auto twoSlicesUp = centre;
    twoSlicesUp[2] += 6.0;

    const auto atCentre = mitk::LongiTrack::GetWindowAnchor(m_Renderer, centre, 1.0);
    const auto away = mitk::LongiTrack::GetWindowAnchor(m_Renderer, twoSlicesUp, 1.0);
    CPPUNIT_ASSERT(atCentre.has_value() && away.has_value());

    CPPUNIT_ASSERT_DOUBLES_EQUAL(6.0, away->PlaneDistance, 1e-6);
    CPPUNIT_ASSERT_EQUAL(2L, std::lround(away->PlaneDistance / away->SliceThickness));

    // Where the point would be on the shown slice.
    CPPUNIT_ASSERT_DOUBLES_EQUAL(atCentre->Position.x(), away->Position.x(), 1.0);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(atCentre->Position.y(), away->Position.y(), 1.0);
  }

  void AnchorIsInLogicalPixels()
  {
    const auto centre = this->PlaneCentre();
    const auto device = mitk::LongiTrack::GetWindowAnchor(m_Renderer, centre, 1.0);
    const auto logical = mitk::LongiTrack::GetWindowAnchor(m_Renderer, centre, 2.0);
    CPPUNIT_ASSERT(device.has_value() && logical.has_value());

    CPPUNIT_ASSERT_DOUBLES_EQUAL(device->Position.x() / 2.0, logical->Position.x(), 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(device->Position.y() / 2.0, logical->Position.y(), 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(device->PixelsPerMillimeter / 2.0, logical->PixelsPerMillimeter, 1e-6);
  }

  void ThreeDRendererHasNoAnchor()
  {
    const auto centre = this->PlaneCentre();
    m_Helper->SetMapperIDToRender3D();

    CPPUNIT_ASSERT(!mitk::LongiTrack::GetWindowAnchor(m_Renderer, centre, 1.0).has_value());
    CPPUNIT_ASSERT(!mitk::LongiTrack::GetWindowAnchor(nullptr, centre, 1.0).has_value());
  }

  void PlateGapIsTwelveMillimetresWithoutAMask()
  {
    const auto anchor = mitk::LongiTrack::GetWindowAnchor(m_Renderer, this->PlaneCentre(), 1.0);
    CPPUNIT_ASSERT(anchor.has_value());

    // About 6 px per mm here, so the 12 mm lie above the 48 px minimum.
    CPPUNIT_ASSERT_EQUAL(static_cast<int>(std::lround(12.0 * anchor->PixelsPerMillimeter)),
      mitk::LongiTrack::GetPlateGap(m_Renderer, *anchor, {}, 1.0));
  }

  void PlateGapKeepsTwelveMillimetresBesideASmallMask()
  {
    const auto centre = this->PlaneCentre();
    const auto anchor = mitk::LongiTrack::GetWindowAnchor(m_Renderer, centre, 1.0);
    CPPUNIT_ASSERT(anchor.has_value());

    CPPUNIT_ASSERT_EQUAL(static_cast<int>(std::lround(12.0 * anchor->PixelsPerMillimeter)),
      mitk::LongiTrack::GetPlateGap(m_Renderer, *anchor, BoxAround(centre, 2.0), 1.0));
  }

  void PlateGapKeepsClearOfALargeMask()
  {
    const auto centre = this->PlaneCentre();
    const auto anchor = mitk::LongiTrack::GetWindowAnchor(m_Renderer, centre, 1.0);
    CPPUNIT_ASSERT(anchor.has_value());

    const int gap = mitk::LongiTrack::GetPlateGap(m_Renderer, *anchor, BoxAround(centre, 20.0), 1.0);
    CPPUNIT_ASSERT_DOUBLES_EQUAL((20.0 + 4.0) * anchor->PixelsPerMillimeter, gap, 1.0);

    const auto plate = mitk::LongiTrack::PlaceBeside(QRect(0, 0, Width, Height), anchor->Position, QSize(40, 40), gap);
    CPPUNIT_ASSERT(plate.has_value());
    CPPUNIT_ASSERT_MESSAGE("the plate stands clear of the mask's edge", plate->left() > anchor->Position.x() + 20.0 * anchor->PixelsPerMillimeter);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackWindowAnchor)
