/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkTestQApplication.h"

#include <QmitkLongiTrackGlyphs.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QImage>
#include <QPixmap>

namespace
{
  using mitk::LongiTrack::EntryGlyph;

  bool ContainsInk(const QPixmap& pixmap, const QColor& ink)
  {
    const auto image = pixmap.toImage().convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < image.height(); ++y)
    {
      for (int x = 0; x < image.width(); ++x)
      {
        const auto pixel = image.pixelColor(x, y);
        if (255 == pixel.alpha() && pixel.rgb() == ink.rgb())
          return true;
      }
    }

    return false;
  }
}

/** The glyph icons on the tracking view's buttons and menu entries. */
class QmitkLongiTrackGlyphsTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkLongiTrackGlyphsTestSuite);
  MITK_TEST(IconsArePaintedAtBothScales);
  MITK_TEST(StepIconsArePaintedAtBothScales);
  MITK_TEST(NoGlyphGivesNoIcon);
  CPPUNIT_TEST_SUITE_END();

  void CheckIcon(const QIcon& icon, const QColor& ink) const
  {
    CPPUNIT_ASSERT(!icon.isNull());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("one pixmap per scale", qsizetype(2), icon.availableSizes().size());

    const auto normal = icon.pixmap(QSize(16, 16), 1.0);
    CPPUNIT_ASSERT(QSize(16, 16) == normal.size());
    CPPUNIT_ASSERT(ContainsInk(normal, ink));

    const auto doubled = icon.pixmap(QSize(16, 16), 2.0);
    CPPUNIT_ASSERT(QSize(32, 32) == doubled.size());
    CPPUNIT_ASSERT_EQUAL(2.0, doubled.devicePixelRatio());
    CPPUNIT_ASSERT(ContainsInk(doubled, ink));
  }

public:
  void setUp() override
  {
    EnsureQApplication();
  }

  void IconsArePaintedAtBothScales()
  {
    const QColor ink(0xf1, 0xf1, 0xf1);

    for (const auto glyph : { EntryGlyph::Undefined, EntryGlyph::Open, EntryGlyph::Accepted, EntryGlyph::Absent, EntryGlyph::NotAssessable })
      this->CheckIcon(QmitkLongiTrackGlyphs::GetIcon(glyph, ink), ink);
  }

  void StepIconsArePaintedAtBothScales()
  {
    using mitk::LongiTrack::Phase;
    const QColor ink(0xf1, 0xf1, 0xf1);

    for (const auto step : { Phase::Prompt, Phase::Propagate, Phase::Segment })
      this->CheckIcon(QmitkLongiTrackGlyphs::GetStepIcon(step, ink), ink);
  }

  void NoGlyphGivesNoIcon()
  {
    CPPUNIT_ASSERT(QmitkLongiTrackGlyphs::GetIcon(EntryGlyph::None, Qt::white).isNull());
    CPPUNIT_ASSERT_MESSAGE("Verify and Review have no button", QmitkLongiTrackGlyphs::GetStepIcon(mitk::LongiTrack::Phase::Verify, Qt::white).isNull());
    CPPUNIT_ASSERT(QmitkLongiTrackGlyphs::GetStepIcon(mitk::LongiTrack::Phase::Review, Qt::white).isNull());
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkLongiTrackGlyphs)
