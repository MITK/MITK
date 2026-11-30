/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkDICOMSegmentationIO.h>

#include <mitkDICOMSegIOMimeTypes.h>
#include <mitkDICOMSegWriterChecks.h>
#include <mitkDICOMSegmentationConstants.h>
#include <mitkDICOMDCMTKTagScanner.h>
#include <mitkDICOMIOHelper.h>
#include <mitkDICOMProperty.h>
#include <mitkDICOMSegmentationPropertyHelper.h>
#include <mitkIDICOMTagsOfInterest.h>
#include <mitkImageAccessByItk.h>
#include <mitkImageCast.h>
#include <mitkLocaleSwitch.h>
#include <mitkPlaneGeometry.h>
#include <mitkPropertyKeyPath.h>
#include <mitkPropertyList.h>
#include <mitkPropertyNameHelper.h>
#include <mitkSegSourceImageRelationRule.h>
#include <mitkSlicedGeometry3D.h>
#include <mitkTemporoSpatialStringProperty.h>


// itk
#include <itkImageRegionConstIterator.h>
#include <itkThresholdImageFilter.h>

// dcmqi
#include <dcmqi/Itk2DicomConverter.h>
#include <dcmqi/Dicom2ItkConverterBase.h>
#include <dcmqi/JSONSegmentationMetaInformationHandler.h>
#include <dcmtk/dcmdata/dcdatset.h>
#include <dcmtk/dcmdata/dcdeftag.h>
#include <dcmtk/dcmdata/dcsequen.h>
#include <dcmtk/dcmdata/dcvrlo.h>
#include <dcmtk/dcmdata/dcvrst.h>
#include <dcmtk/dcmdata/dcvrui.h>
#include <dcmtk/dcmdata/dcvrut.h>
#include <dcmtk/dcmfg/fgderimg.h>
#include <dcmtk/dcmfg/fginterface.h>
#include <dcmtk/dcmfg/fgplanpo.h>
#include <dcmtk/dcmfg/fgtypes.h>
#include <dcmtk/dcmseg/segdoc.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <iomanip>
#include <limits>
#include <set>
#include <sstream>

namespace
{
  // Writer IO options. Names are user-facing in the file IO dialog, so the
  // wording is the same shape as the existing Multilabel writer options
  // ("Save strategy" / "Instance value").
  constexpr const char *OPTION_SYNTHESIS_MODE = "Strict / synthetic mode";
  constexpr const char *OPTION_SYNTHESIS_MODE_STRICT = "strict";
  constexpr const char *OPTION_SYNTHESIS_MODE_SYNTHETIC = "synthetic";
  constexpr const char *OPTION_ENCODING = "Segmentation encoding";
  constexpr const char *OPTION_ENCODING_LABELMAP = "labelmap";
  constexpr const char *OPTION_ENCODING_BINARY = "binary";

  // Format one MissingItem to human-readable for exception messages. The
  // structured shape (Scope, identifier, description) is preserved for
  // diagnostic tooling; the formatter is the textual face the user sees.
  std::string FormatMissingItem(const mitk::DICOMSegmentationPropertyHelper::MissingItem &m)
  {
    std::ostringstream out;
    switch (m.scope)
    {
      case mitk::DICOMSegmentationPropertyHelper::MissingItem::Scope::Segmentation:
        out << "[segmentation] " << m.description;
        break;
      case mitk::DICOMSegmentationPropertyHelper::MissingItem::Scope::Group:
        out << "[group " << m.identifier << "] " << m.description;
        break;
      case mitk::DICOMSegmentationPropertyHelper::MissingItem::Scope::Label:
        out << "[label " << m.identifier << "] " << m.description;
        break;
    }
    return out.str();
  }

  // The labels of a group in the order the writer hands them to dcmqi. dcmqi numbers the segments
  // 1..N in that order, skipping a label without voxels because it creates segments only for values
  // present in the image, and the reader takes the segment number as label value. Ascending value
  // order thus gives every label with voxels its rank among them: if these have values 1..N, they
  // keep them, in both encodings. The segment images and the segment metadata are paired by
  // position, so both are built from this one order.
  mitk::MultiLabelSegmentation::LabelValueVectorType GetLabelValuesInSegmentOrder(
    const mitk::MultiLabelSegmentation *seg, unsigned int layer)
  {
    auto labelValues = seg->GetLabelValuesByGroup(layer);
    std::sort(labelValues.begin(), labelValues.end());
    return labelValues;
  }

  // The values that occur in a group image as the writer hands it to dcmqi. The writer refuses values
  // above 32767 before writing, so none turned negative in the cast to the image's short.
  std::set<mitk::MultiLabelSegmentation::LabelValueType> GetValuesWithVoxels(
    const mitk::DICOMSegmentationIO::itkInternalImageType &image)
  {
    std::set<mitk::MultiLabelSegmentation::LabelValueType> values;
    itk::ImageRegionConstIterator<mitk::DICOMSegmentationIO::itkInternalImageType> it(&image, image.GetBufferedRegion());
    for (; !it.IsAtEnd(); ++it)
    {
      if (it.Get() != 0)
        values.insert(static_cast<mitk::MultiLabelSegmentation::LabelValueType>(it.Get()));
    }
    return values;
  }

  bool AreOneToN(const mitk::MultiLabelSegmentation::LabelValueVectorType &values)
  {
    for (std::size_t i = 0; i < values.size(); ++i)
    {
      if (values[i] != static_cast<mitk::MultiLabelSegmentation::LabelValueType>(i + 1))
        return false;
    }
    return true;
  }

  // dcmqi takes label values as short (Itk2DicomConverter), and so does the writer's internal
  // image type; a larger value would turn negative and its segment would be dropped silently.
  constexpr auto MAX_WRITABLE_LABEL_VALUE =
    std::numeric_limits<mitk::DICOMSegmentationIO::itkInternalImageType::PixelType>::max();

  // SEG requires a Segmented Property Type (0062,000F). The writer writes the label's own if it is
  // complete, else a stand-in with this meaning.
  constexpr const char *STAND_IN_TYPE_MEANING = "Morphologically altered structure";

  bool HasCompleteSegmentedPropertyType(const mitk::Label &label)
  {
    const auto type = label.GetSegmentedPropertyType();
    return type.has_value() && !type->GetValue().empty() && !type->GetScheme().empty() && !type->GetMeaning().empty();
  }

  // DICOM counts a text value of spaces only as empty, and DCMTK refuses it where the value is Type 1.
  // A backslash, which DCMTK also strips from an LO value, does not count: the LO check refuses it.
  bool IsBlank(const std::string &value)
  {
    return value.find_first_not_of(' ') == std::string::npos;
  }

  // Segment Label (0062,0005) is Type 1. For a label without a name dcmqi takes the description,
  // else the meaning of the Segmented Property Type, past the writer's checks and uncut. The writer
  // makes that choice itself, so that the value written is the one checked and fitted into LO. A name
  // or description of spaces only counts as none.
  std::string SegmentLabelOf(const mitk::Label &label)
  {
    if (auto name = label.GetName(); !IsBlank(name))
      return name;
    if (auto description = label.GetDescription(); !IsBlank(description))
      return description;
    return HasCompleteSegmentedPropertyType(label) ? label.GetSegmentedPropertyType()->GetMeaning()
                                                   : std::string(STAND_IN_TYPE_MEANING);
  }

  // The writer writes no Specific Character Set, so the default repertoire applies to the text dcmqi
  // takes from a label, and DCMTK refuses other values inside dcmqi: the Segment Label (0062,0005)
  // and the Segment Algorithm Name (0062,0009), which are LO and in which a backslash would separate
  // two values, when dcmqi sets them; the Segment Description (0062,0006, ST) and the Tracking ID
  // (0062,0020, UT) only when dcmqi writes the file of the group. An invalid Tracking UID (0062,0021)
  // dcmqi leaves out silently. Checking each value with DCMTK's own rule names label and attribute.
  void CheckWritableLabel(const mitk::Label &label, mitk::MultiLabelSegmentation::GroupIndexType group)
  {
    const auto refuse = [&label, group](const std::string &reason) {
      mitkThrowException(mitk::DICOMSegUnrepresentableValueException)
        << "Cannot write label " << label.GetValue() << " (\"" << label.GetName() << "\") of group " << group
        << " as DICOM SEG: " << reason;
    };
    const std::string loRule = "\" may hold only printable ASCII characters and no backslash.";
    const std::string textRule = "\" may hold only ASCII characters and no control characters other than tab, "
                                 "line feed, form feed, carriage return and escape.";

    if (label.GetValue() > MAX_WRITABLE_LABEL_VALUE)
      refuse("label values above " + std::to_string(MAX_WRITABLE_LABEL_VALUE) + " are not supported.");

    const std::string segmentLabel = SegmentLabelOf(label);
    std::string origin;
    if (IsBlank(label.GetName()))
      origin = IsBlank(label.GetDescription())
                 ? " It is the meaning of its Segmented Property Type, as the label has neither name nor description."
                 : " It is its description, as the label has no name.";
    if (IsBlank(segmentLabel))
      refuse("its Segment Label \"" + segmentLabel + "\" holds only spaces, which DICOM counts as empty." + origin);
    if (DcmLongString::checkStringValue(segmentLabel.c_str(), "1").bad())
      refuse("its Segment Label \"" + segmentLabel + loRule + origin);

    // dcmqi writes the algorithm name of these types only; the writer writes an undefined type as
    // MANUAL.
    const auto algorithmType = label.GetAlgorithmType();
    if (algorithmType == mitk::Label::AlgorithmType::AUTOMATIC ||
        algorithmType == mitk::Label::AlgorithmType::SEMIAUTOMATIC)
    {
      const std::string algorithmName = label.GetAlgorithmName();
      if (DcmLongString::checkStringValue(algorithmName.c_str(), "1").bad())
        refuse("its Segment Algorithm Name \"" + algorithmName + loRule);
    }

    // For ST and UT the second argument of checkStringValue is the character set, not the value
    // multiplicity; passing one would switch the check off.
    const std::string description = label.GetDescription();
    if (DcmShortText::checkStringValue(description.c_str()).bad())
      refuse("its Segment Description \"" + description + textRule);

    const std::string trackingID = label.GetTrackingID();
    if (DcmUnlimitedText::checkStringValue(trackingID.c_str()).bad())
      refuse("its Tracking ID \"" + trackingID + textRule);

    const std::string trackingUID = label.GetTrackingUID();
    if (!trackingUID.empty() && DcmUniqueIdentifier::checkStringValue(trackingUID.c_str(), "1").bad())
      refuse("its Tracking UID \"" + trackingUID + "\" is no valid DICOM UID.");
  }

  // These refusals depend on the labels alone and no mode avoids them, so they are checked for all
  // groups before anything else: the strict-mode refusal promises that synthetic mode can succeed,
  // synthetic mode changes the segmentation, and the groups are written one after the other.
  void CheckWritableLabels(const mitk::MultiLabelSegmentation &seg)
  {
    for (mitk::MultiLabelSegmentation::GroupIndexType group = 0; group < seg.GetNumberOfGroups(); ++group)
    {
      const auto labelValues = seg.GetLabelValuesByGroup(group);
      // A SEG holds at least one segment (the Segment Sequence is Type 1), and dcmqi reads the
      // image of the first one without checking that there is one.
      if (labelValues.empty())
      {
        mitkThrow() << "Cannot write group " << group << " as DICOM SEG: it has no labels, and a DICOM SEG needs "
                    << "at least one segment. Add a label to the group or remove the group.";
      }
      for (const auto &label : seg.GetConstLabelsByValue(labelValues))
        CheckWritableLabel(*label, group);
    }
  }

  // Each Referenced Series item names its series, so every relation with per-slice source
  // references must name a valid source series, although dcmqi today files all references under the
  // series of the first item (see BuildSourceItemsFromProperties). dcmqi also needs the SOP Instance
  // and SOP Class UIDs of each source image it references; DCMTK refuses an invalid UID inside dcmqi.
  // Relations without per-slice UIDs, such as those to images without DICOM tags, contribute no
  // references. No mode can make these UIDs up, so they are checked before anything else, for the
  // reasons given at CheckWritableLabels.
  void CheckWritableSourceRelations(const mitk::MultiLabelSegmentation &seg)
  {
    for (const auto &relation : mitk::SegSourceImageRelationRule::GetSourceImageRelations(&seg))
    {
      if (relation.instanceUIDsPerSlice.IsNull() || relation.classUIDsPerSlice.IsNull())
        continue;

      const auto refuse = [&relation](const std::string &reason) {
        mitkThrow() << "Cannot write the source-image relation " << relation.relationUID << " as DICOM SEG: " << reason;
      };

      const auto &seriesUID = relation.sourceSeriesInstanceUID;
      if (seriesUID.empty())
        refuse("it names no source series (0020,000E).");
      if (DcmUniqueIdentifier::checkStringValue(seriesUID.c_str(), "1").bad())
        refuse("its source series UID \"" + seriesUID + "\" (0020,000E) is no valid DICOM UID.");

      // The slices BuildSourceItemsFromProperties takes references from.
      for (const auto slice : relation.instanceUIDsPerSlice->GetAvailableSlices(0))
      {
        const auto instanceUID = relation.instanceUIDsPerSlice->GetValue(0, slice);
        if (instanceUID.empty())
          continue;
        if (DcmUniqueIdentifier::checkStringValue(instanceUID.c_str(), "1").bad())
          refuse("the SOP Instance UID \"" + instanceUID + "\" (0008,0018) of slice " + std::to_string(slice) +
                 " is no valid DICOM UID.");

        const auto classUID = relation.classUIDsPerSlice->GetValue(0, slice);
        if (classUID.empty())
          refuse("slice " + std::to_string(slice) + " names no SOP Class UID (0008,0016).");
        if (DcmUniqueIdentifier::checkStringValue(classUID.c_str(), "1").bad())
          refuse("the SOP Class UID \"" + classUID + "\" (0008,0016) of slice " + std::to_string(slice) +
                 " is no valid DICOM UID.");
      }
    }
  }

  // A value of VR LO has at most 64 characters, which DCMTK does not check on write. Longer values
  // are cut and marked, so the exported value shows that it is incomplete. The cut never splits a
  // UTF-8 sequence.
  std::string FitIntoLO(const std::string &value, const std::string &description)
  {
    constexpr std::string::size_type maxLOLength = 64;
    if (value.length() <= maxLOLength)
      return value;

    const std::string truncationIndicator = "[...]";
    auto cut = maxLOLength - truncationIndicator.length();
    while (cut > 0 && (static_cast<unsigned char>(value[cut]) & 0xC0) == 0x80)
      --cut;

    MITK_WARN << description << " exceeds the DICOM LO limit of " << maxLOLength
              << " characters and is truncated for export. Full value: " << value;
    return value.substr(0, cut) + truncationIndicator;
  }

  // dcmqi computes the CIELab value from 8 bit sRGB.
  unsigned int ToEightBit(float colorComponent)
  {
    return static_cast<unsigned int>(std::lround(colorComponent * 255.f));
  }

  // Copy one top-level DICOM tag from seg's property list into dst if the
  // seg carries the value. dcmqi reads Patient / Study / FoR off the
  // first dcmDatasets entry via importHierarchy and reads
  // SeriesInstanceUID off the same entry for the SEG's top-level
  // ReferencedSeriesSequence, so the source DcmItem must carry the
  // values back even when MITK already has them on the seg itself.
  bool CopyTopLevelDICOMTagToItem(const mitk::MultiLabelSegmentation *seg,
                                  unsigned int group,
                                  unsigned int element,
                                  const DcmTagKey &targetTag,
                                  DcmItem &dst)
  {
    const auto key = mitk::GeneratePropertyNameForDICOMTag(group, element);
    const auto prop = seg->GetConstProperty(key);
    if (prop.IsNull())
      return false;
    const std::string value = prop->GetValueAsString();
    return dst.putAndInsertString(targetTag, value.c_str()).good();
  }

  // Stamp the Patient / Study / Frame-of-Reference identifying tags from
  // the seg onto the source DcmItem dcmqi treats as dcmDatasets[0], plus
  // the body part examined, which dcmqi inherits from that item. Apart from
  // the body part, the tag set mirrors what
  // DICOMQIPropertyHelper::DeriveDICOMSourceProperties historically copied
  // from the source image, so a round trip preserves the same identifying
  // information that the legacy path would have.
  void StampSegIdentityOnSourceItem(const mitk::MultiLabelSegmentation *seg, DcmItem &dst)
  {
    // Patient module
    CopyTopLevelDICOMTagToItem(seg, 0x0010, 0x0010, DCM_PatientName, dst);
    CopyTopLevelDICOMTagToItem(seg, 0x0010, 0x0020, DCM_PatientID, dst);
    CopyTopLevelDICOMTagToItem(seg, 0x0010, 0x0030, DCM_PatientBirthDate, dst);
    CopyTopLevelDICOMTagToItem(seg, 0x0010, 0x0040, DCM_PatientSex, dst);
    // Study module
    CopyTopLevelDICOMTagToItem(seg, 0x0020, 0x000D, DCM_StudyInstanceUID, dst);
    CopyTopLevelDICOMTagToItem(seg, 0x0020, 0x0010, DCM_StudyID, dst);
    CopyTopLevelDICOMTagToItem(seg, 0x0008, 0x0020, DCM_StudyDate, dst);
    CopyTopLevelDICOMTagToItem(seg, 0x0008, 0x0030, DCM_StudyTime, dst);
    CopyTopLevelDICOMTagToItem(seg, 0x0008, 0x0050, DCM_AccessionNumber, dst);
    CopyTopLevelDICOMTagToItem(seg, 0x0008, 0x0090, DCM_ReferringPhysicianName, dst);
    CopyTopLevelDICOMTagToItem(seg, 0x0008, 0x1030, DCM_StudyDescription, dst);
    // Frame of Reference module
    CopyTopLevelDICOMTagToItem(seg, 0x0020, 0x0052, DCM_FrameOfReferenceUID, dst);
    CopyTopLevelDICOMTagToItem(seg, 0x0020, 0x1040, DCM_PositionReferenceIndicator, dst);
    // Body part examined describes the series, so dcmqi inherits it from the source; the
    // segmentation's own property is its only source. The codes of a label describe one segment.
    CopyTopLevelDICOMTagToItem(seg, 0x0018, 0x0015, DCM_BodyPartExamined, dst);
  }

  // dcmqi takes the patient, study and frame of reference over from the first source item, and
  // DCMTK checks them when it writes the SEG, which then fails without naming the value. The item
  // checked is the one the writer hands to dcmqi, with the rule DCMTK applies; of the lengths, it
  // checks those of UI, CS and TM values, not those of PN, LO and SH. Body Part Examined is left
  // out: dcmqi copies it into the SEG after that check. Synthetic mode keeps a value that is
  // present, so no mode avoids these refusals, and they are checked before anything else, for the
  // reasons given at CheckWritableLabels.
  void CheckWritableIdentity(const mitk::MultiLabelSegmentation &seg)
  {
    // DCMTK looks the character set of a value up in the surrounding dataset. The writer writes
    // none, so the default repertoire applies, which DCMTK also takes from "ISO_IR 6".
    DcmDataset item;
    item.putAndInsertString(DCM_SpecificCharacterSet, "ISO_IR 6");
    StampSegIdentityOnSourceItem(&seg, item);
    for (unsigned long i = 0; i < item.card(); ++i)
    {
      auto *element = item.getElement(i);
      DcmTag tag = element->getTag();
      if (tag == DCM_SpecificCharacterSet || tag == DCM_BodyPartExamined)
        continue;

      std::ostringstream tagText;
      tagText << '(' << std::uppercase << std::hex << std::setfill('0') << std::setw(4) << tag.getGroup() << ','
              << std::setw(4) << tag.getElement() << ')';

      // DCMTK's write refuses an empty Type 1 value before it checks the value. Of the Type 1
      // attributes on the item, DCMTK invents an empty Study Instance UID, but dcmqi mints a Frame of
      // Reference UID only if the item has none, not if it is empty.
      if (tag == DCM_FrameOfReferenceUID && element->isEmpty())
        mitkThrow() << "Cannot write the segmentation as DICOM SEG: its " << tag.getTagName() << " " << tagText.str()
                    << " is empty, which DICOM does not allow. Remove the property so that synthetic mode mints "
                    << "one, or set a valid UID.";

      // DCMTK's write treats only these results as errors.
      const auto check = element->checkValue("1", OFTrue);
      if (check != EC_InvalidCharacter && check != EC_ValueRepresentationViolated &&
          check != EC_ValueMultiplicityViolated && check != EC_MaximumLengthViolated)
        continue;

      OFString value;
      element->getOFStringArray(value);
      mitkThrow() << "Cannot write the segmentation as DICOM SEG: its " << tag.getTagName() << " " << tagText.str()
                  << " \"" << value.c_str() << "\" is no valid " << DcmVR(element->getVR()).getVRName()
                  << " value without Specific Character Set (" << check.text() << ").";
    }
  }

  // Format a double as a DICOM Decimal String (DS). DS is capped at 16
  // bytes per value, but the default std::ostream precision (6) loses
  // sub-mm geometry for images far from the origin or with sub-mm
  // spacing, and downstream tooling that round-trips through
  // PlaneGeometry's metric arithmetic can then land on an off-by-one
  // slice index. Emit the most precise representation that still fits the
  // 16-byte budget: start at the round-trip precision (max_digits10) and
  // step the precision down until the formatted value fits.
  std::string FormatDicomDS(double value)
  {
    for (int precision = std::numeric_limits<double>::max_digits10; precision >= 1; --precision)
    {
      std::ostringstream out;
      out << std::setprecision(precision) << value;
      if (out.str().size() <= 16)
        return out.str();
    }
    // Degenerate magnitudes cannot fit 16 bytes at any precision; hand
    // back the shortest form rather than an over-long string the VR
    // forbids.
    std::ostringstream out;
    out << std::setprecision(1) << value;
    return out.str();
  }

  // Join DICOM DS components with the DS value-multiplicity separator.
  std::string JoinDicomDS(std::initializer_list<double> values)
  {
    std::string result;
    bool first = true;
    for (const double value : values)
    {
      if (!first)
        result += "\\";
      result += FormatDicomDS(value);
      first = false;
    }
    return result;
  }

  // Stamp ImageOrientationPatient on dst from the seg's group geometry.
  // dcmqi does not read IOP from individual source datasets for the
  // slice mapping (it uses IPP only) but the value belongs on a
  // well-formed source DICOM image and downstream consumers expect it.
  void StampImageOrientationOnSourceItem(const mitk::Image *groupImage, DcmItem &dst)
  {
    if (groupImage == nullptr || groupImage->GetGeometry() == nullptr)
      return;
    auto row = groupImage->GetGeometry()->GetAxisVector(0);
    auto col = groupImage->GetGeometry()->GetAxisVector(1);
    row.Normalize();
    col.Normalize();
    const auto iop = JoinDicomDS({row[0], row[1], row[2], col[0], col[1], col[2]});
    dst.putAndInsertString(DCM_ImageOrientationPatient, iop.c_str());
  }

  // Format an IPP value for one slice of a group image: the centre of its first
  // voxel, which is DICOM's ImagePositionPatient convention. dcmqi places the
  // frames of the SEG through the index-to-world transform of the ITK image it
  // builds from the group image, and maps each source item to the slice its IPP
  // falls into (TransformPhysicalPointToIndex). The position therefore comes
  // from the same transform, not from the slice planes, which setting the
  // transform of a sliced geometry leaves unchanged. The requirement on this
  // string is "round-trips through the seg's geometry," not exact string
  // equality. A slice outside the image yields a position dcmqi maps to no frame.
  std::string FormatIPPForSlice(const mitk::Image *groupImage,
                                mitk::TemporoSpatialStringProperty::IndexValueType sliceIndex)
  {
    const auto *geometry = groupImage->GetGeometry();
    if (geometry == nullptr)
      return {};
    mitk::Point3D index;
    mitk::FillVector3D(index, 0.0, 0.0, static_cast<mitk::ScalarType>(sliceIndex));
    mitk::Point3D position;
    geometry->IndexToWorld(index, position);
    return JoinDicomDS({position[0], position[1], position[2]});
  }

  // Read SegmentsOverlap (0062,0013) and decide if the reader must assume
  // overlapping segments. Used only by the binary read branch: each segment
  // image arrives separately and the reader has to choose between one shared
  // MITK group (non-overlap) and one group per segment (overlap). The labelmap
  // (Sup 243) branch ignores the flag because labelmap encoding already
  // forbids overlap within a single SEG file.
  bool ShouldAssumeOverlappingSegments(DcmDataset &dataSet)
  {
    OFString overlapValue;
    if (dataSet.findAndGetOFString(DCM_SegmentsOverlap, overlapValue).bad())
      return true;
    // DCM permits NO, YES, UNDEFINED. Normalise (trim + uppercase) before
    // comparing so leading/trailing whitespace and lower/mixed case from
    // non-compliant producers are tolerated. Only an explicit "NO" opts out
    // of the overlap-safe path; "UNDEFINED" and absence keep the
    // conservative assume-overlap default.
    std::string normalized(overlapValue.c_str());
    const auto firstNonSpace = normalized.find_first_not_of(" \t\r\n\f\v");
    if (firstNonSpace == std::string::npos)
      return true;
    const auto lastNonSpace = normalized.find_last_not_of(" \t\r\n\f\v");
    normalized = normalized.substr(firstNonSpace, lastNonSpace - firstNonSpace + 1);
    for (auto &ch : normalized)
      if (ch >= 'a' && ch <= 'z')
        ch = static_cast<char>(ch - 'a' + 'A');
    return normalized != "NO";
  }

  // Resolve a display name for a DICOM SEG segment. Mirrors the historical
  // fallback chain: SegmentLabel -> SegmentedPropertyType code meaning (with
  // optional modifier) -> string form of the numeric segment id.
  OFString DeriveLabelName(dcmqi::SegmentAttributes &segmentAttribute)
  {
    OFString labelName = segmentAttribute.getSegmentLabel();
    if (!labelName.empty())
      return labelName;

    if (segmentAttribute.getSegmentedPropertyTypeCodeSequence() != nullptr)
    {
      segmentAttribute.getSegmentedPropertyTypeCodeSequence()->getCodeMeaning(labelName);
      if (segmentAttribute.getSegmentedPropertyTypeModifierCodeSequence() != nullptr)
      {
        OFString modifier;
        segmentAttribute.getSegmentedPropertyTypeModifierCodeSequence()->getCodeMeaning(modifier);
        labelName.append(" (").append(modifier).append(")");
      }
      return labelName;
    }

    return OFString(std::to_string(segmentAttribute.getLabelID()).c_str());
  }

  // One source-image reference seen on one SEG frame.
  //
  // frameIndex is the SEG's own functional-group ordinal (0-based), kept only
  // for diagnostics. sliceIndex is the geometry slice the frame's content
  // actually occupies in the reconstructed MITK volume: dcmqi places each frame
  // at the slice its ImagePositionPatient maps to (TransformPhysicalPointToIndex
  // on the ITK image it builds), which equals frameIndex only for physically
  // Z-ordered, gap-free SEGs. The per-slice relation property is therefore keyed
  // by sliceIndex, not by the ordinal.
  struct SegSourceFrameRef
  {
    Uint32 frameIndex;
    mitk::TemporoSpatialStringProperty::IndexValueType sliceIndex;
    std::string sopInstanceUID;
    std::string sopClassUID;
  };

  // A set of per-frame source references that share one source series.
  // The DICOM SEG IOD's top-level ReferencedSeriesSequence has exactly one
  // item per source series, so this 1:1 corresponds to one connect call on
  // the relation rule.
  struct SegSourceSeriesGroup
  {
    std::string seriesInstanceUID;
    std::vector<SegSourceFrameRef> frames;
  };

  // Frames that carry no derivation reference are silently skipped: the
  // SEG IOD makes the Derivation Image FG type 1C, so absence is DICOM-legal
  // and simply means "no source image is recorded for that frame."
  //
  // groupGeometry is the seg's reconstructed group-image geometry; it maps each
  // frame's ImagePositionPatient back to the geometry slice dcmqi placed the
  // frame at (see SegSourceFrameRef). All MITK groups of one SEG share one
  // world geometry, so group 0's geometry is representative.
  //
  // A frame whose Plane Position (Patient) is unreadable, or whose resolved
  // slice index falls outside [0, slice count), is warned about and dropped
  // rather than keyed at its ordinal: keying at the ordinal could collide with
  // a legitimately resolved slice and silently mis-attribute a source. dcmqi
  // already requires a per-frame Plane Position to reconstruct the volume at all
  // (computeVolumeExtent returns EXIT_FAILURE otherwise), so the unreadable-IPP
  // path is defensive, not expected; dropping a frame loses only that frame's
  // provenance and never mis-keys another slice. Mirrors the skip-and-warn
  // idiom GroupPerFrameRefsBySeries uses for unresolved series.
  //
  // segDoc is non-const because DCMTK's getFunctionalGroups / getNumberOfFrames
  // have no const overload.
  //
  // \pre groupGeometry must not be null. A slice index cannot be resolved
  // without the geometry, so a null geometry is a caller error and throws
  // rather than silently yielding no relations; DoRead's surrounding catch
  // turns it into a warn-and-degrade because source relations are optional
  // provenance.
  std::vector<SegSourceFrameRef> CollectPerFrameSourceRefs(DcmSegmentation& segDoc,
                                                           const mitk::SlicedGeometry3D* groupGeometry)
  {
    if (groupGeometry == nullptr)
      mitkThrow() << "CollectPerFrameSourceRefs requires the seg's group geometry to resolve "
                     "per-frame slice indices.";

    std::vector<SegSourceFrameRef> result;
    FGInterface& fgInterface = segDoc.getFunctionalGroups();
    const size_t numFrames = segDoc.getNumberOfFrames();
    const unsigned int sliceCount = groupGeometry->GetSlices();

    for (size_t f = 0; f < numFrames; ++f)
    {
      OFBool isPerFrame = OFFalse;
      auto* fg = fgInterface.get(static_cast<Uint32>(f), DcmFGTypes::EFG_DERIVATIONIMAGE, isPerFrame);
      auto* derImg = OFstatic_cast(FGDerivationImage*, fg);
      if (derImg == nullptr)
        continue;

      // Resolve this frame's geometry slice from its Plane Position (Patient).
      // The Float64 triple-getter avoids per-component OFString parsing and any
      // locale concern (DoRead already runs under LocaleSwitch("C")).
      OFBool isPerFramePos = OFFalse;
      auto* posFg = fgInterface.get(static_cast<Uint32>(f), DcmFGTypes::EFG_PLANEPOSPATIENT, isPerFramePos);
      auto* planePos = OFstatic_cast(FGPlanePosPatient*, posFg);
      Float64 x = 0.0;
      Float64 y = 0.0;
      Float64 z = 0.0;
      if (planePos == nullptr || planePos->getImagePositionPatient(x, y, z).bad())
      {
        MITK_WARN << "DICOM SEG frame " << f << " has no usable Plane Position (Patient); "
                  << "dropping its source-image reference (slice cannot be resolved).";
        continue;
      }
      mitk::Point3D ipp;
      ipp[0] = x;
      ipp[1] = y;
      ipp[2] = z;

      itk::Index<3> index;
      groupGeometry->WorldToIndex(ipp, index);
      if (index[2] < 0 || static_cast<unsigned int>(index[2]) >= sliceCount)
      {
        MITK_WARN << "DICOM SEG frame " << f << " maps to out-of-range slice " << index[2]
                  << " (volume has " << sliceCount << " slices); "
                  << "dropping its source-image reference.";
        continue;
      }
      const auto sliceIndex =
        static_cast<mitk::TemporoSpatialStringProperty::IndexValueType>(index[2]);

      OFVector<DerivationImageItem*>& derItems = derImg->getDerivationImageItems();
      for (auto* derItem : derItems)
      {
        if (derItem == nullptr)
          continue;
        OFVector<SourceImageItem*>& srcItems = derItem->getSourceImageItems();
        for (auto* srcItem : srcItems)
        {
          if (srcItem == nullptr)
            continue;
          OFString sopInstance;
          OFString sopClass;
          // ImageSOPInstanceReferenceMacro inherits the two getters from
          // SOPInstanceReferenceMacro; the macro is held by value on the
          // SourceImageItem.
          srcItem->getImageSOPInstanceReference().getReferencedSOPInstanceUID(sopInstance);
          srcItem->getImageSOPInstanceReference().getReferencedSOPClassUID(sopClass);
          if (sopInstance.empty())
            continue;
          result.push_back({static_cast<Uint32>(f), sliceIndex, sopInstance.c_str(), sopClass.c_str()});
        }
      }
    }

    return result;
  }

  // An empty result means the SEG has no top-level series references at
  // all (DICOM-legal type 1C absence) and the per-series grouping below
  // degenerates to "no relations." Parameter is non-const because DCMTK's
  // findAndGet* are not const-overloaded.
  std::map<std::string, std::set<std::string>>
    CollectSourceInstancesBySeries(DcmDataset& dataset)
  {
    std::map<std::string, std::set<std::string>> result;
    DcmSequenceOfItems* refSeriesSeq = nullptr;
    if (dataset.findAndGetSequence(DCM_ReferencedSeriesSequence, refSeriesSeq).bad()
        || refSeriesSeq == nullptr)
      return result;

    for (unsigned long i = 0; i < refSeriesSeq->card(); ++i)
    {
      DcmItem* item = refSeriesSeq->getItem(i);
      if (item == nullptr)
        continue;

      OFString seriesUID;
      if (item->findAndGetOFString(DCM_SeriesInstanceUID, seriesUID).bad() || seriesUID.empty())
        continue;

      auto& instanceSet = result[seriesUID.c_str()];

      DcmSequenceOfItems* refInstSeq = nullptr;
      if (item->findAndGetSequence(DCM_ReferencedInstanceSequence, refInstSeq).bad()
          || refInstSeq == nullptr)
        continue;

      for (unsigned long j = 0; j < refInstSeq->card(); ++j)
      {
        DcmItem* instItem = refInstSeq->getItem(j);
        if (instItem == nullptr)
          continue;
        OFString sopInstance;
        if (instItem->findAndGetOFString(DCM_ReferencedSOPInstanceUID, sopInstance).good()
            && !sopInstance.empty())
        {
          instanceSet.insert(sopInstance.c_str());
        }
      }
    }

    return result;
  }

  // Invert the per-frame refs against the series map. Frames whose source
  // SOPInstanceUID matches no known series are warned about and dropped
  // from any group: this indicates a malformed SEG, not a reader-side
  // failure mode, so the seg still loads but the unresolved frame is not
  // attributed to a relation.
  std::vector<SegSourceSeriesGroup> GroupPerFrameRefsBySeries(
    const std::vector<SegSourceFrameRef>& frameRefs,
    const std::map<std::string, std::set<std::string>>& seriesToInstances)
  {
    std::vector<SegSourceSeriesGroup> groups;
    if (seriesToInstances.empty())
      return groups;

    std::map<std::string, size_t> seriesToGroupIndex;
    for (const auto& frameRef : frameRefs)
    {
      const std::string* matchedSeries = nullptr;
      for (const auto& [seriesUID, instanceSet] : seriesToInstances)
      {
        if (instanceSet.count(frameRef.sopInstanceUID) > 0)
        {
          matchedSeries = &seriesUID;
          break;
        }
      }

      if (matchedSeries == nullptr)
      {
        MITK_WARN << "DICOM SEG references source SOP Instance " << frameRef.sopInstanceUID
                  << " on frame " << frameRef.frameIndex
                  << " but the SEG's ReferencedSeriesSequence does not declare it; "
                  << "skipping frame from source-image relation population.";
        continue;
      }

      auto [it, inserted] = seriesToGroupIndex.try_emplace(*matchedSeries, groups.size());
      if (inserted)
      {
        SegSourceSeriesGroup g;
        g.seriesInstanceUID = *matchedSeries;
        groups.push_back(std::move(g));
      }
      groups[it->second].frames.push_back(frameRef);
    }

    return groups;
  }

  // The PropertyList is an ad-hoc IPropertyProvider built only to feed
  // the rule's instance Connect overload; it has no lifetime beyond this
  // scope.
  void PopulateSourceImageRelations(mitk::MultiLabelSegmentation& seg,
                                    const std::vector<SegSourceSeriesGroup>& groups)
  {
    if (groups.empty())
      return;

    auto rule = mitk::SegSourceImageRelationRule::New();

    for (const auto& group : groups)
    {
      auto perSliceInstance = mitk::TemporoSpatialStringProperty::New();
      auto perSliceClass = mitk::TemporoSpatialStringProperty::New();
      for (const auto& frameRef : group.frames)
      {
        // Single time step in the SEG IOD. Key by the geometry slice the
        // frame's content occupies (resolved from the frame's IPP in
        // CollectPerFrameSourceRefs), NOT the SEG frame ordinal, so the
        // per-slice property aligns with the MITK volume even when the SEG's
        // per-frame groups are not in physical-Z order.
        //
        // In an overlapping / multi-segment SEG several frames can resolve to
        // the same slice. For a well-formed SEG they all reference the same
        // source slice, so the value is identical and the re-write is a no-op.
        // A genuinely different value at the same slice signals an inconsistent
        // SEG; warn (last writer wins) so the otherwise-silent collapse is
        // diagnosable. GetValue(0, slice) returns "" when nothing is stored.
        const auto existing = perSliceInstance->GetValue(0, frameRef.sliceIndex);
        if (!existing.empty() && existing != frameRef.sopInstanceUID)
          MITK_WARN << "DICOM SEG slice " << frameRef.sliceIndex << " is referenced by two "
                    << "different source instances (" << existing << " vs "
                    << frameRef.sopInstanceUID << "); keeping the latter. The SEG's "
                    << "per-frame source references are inconsistent for this slice.";
        perSliceInstance->SetValue(0, frameRef.sliceIndex, frameRef.sopInstanceUID);
        // Mirror the migration helper's shape: only stamp SOPClass when
        // it is non-empty, so GetAvailableSlices(0) reports a consistent
        // cardinality across both upstream paths.
        if (!frameRef.sopClassUID.empty())
          perSliceClass->SetValue(0, frameRef.sliceIndex, frameRef.sopClassUID);
      }

      rule->Connect(&seg, perSliceInstance, perSliceClass, group.seriesInstanceUID);
    }
  }

  // Build the source-image DcmItems dcmqi expects from the seg's
  // SegSourceImageRelationRule properties and its own per-frame geometry.
  //
  // One DcmItem per (relation, slice) entry. Each item carries the source
  // SOPInstance UID and SOPClass UID from the rule's per-slice properties,
  // and an ImagePositionPatient string derived from the seg's own geometry
  // at that slice index. The first emitted item additionally stamps
  // Patient / Study / FrameOfReferenceUID and SeriesInstanceUID from the
  // seg's own DICOM-tag properties because dcmqi reads Patient / Study /
  // FoR off dcmDatasets[0] via importHierarchy and uses dcmDatasets[0]'s
  // SeriesInstanceUID for the SEG's top-level ReferencedSeriesSequence.
  //
  // Relations whose per-slice properties are null are silently skipped
  // (ID-layer-only relations carry no per-frame UIDs and have nothing
  // to contribute on this path). Slices whose SOPInstanceUID or formatted
  // IPP is empty are skipped for the same reason — there is no usable
  // per-frame source reference to emit.
  //
  // Items are returned as unique_ptr so the caller controls their
  // lifetime. The dcmqi call needs a vector of raw DcmItem pointers; the
  // caller materialises that view before invoking the converter.
  //
  // \pre seg must be a valid pointer.
  // \pre layer must be a valid group index of seg.
  // \pre CheckWritableSourceRelations(*seg) passed.
  std::vector<std::unique_ptr<DcmItem>>
  BuildSourceItemsFromProperties(const mitk::MultiLabelSegmentation *seg, unsigned int layer)
  {
    std::vector<std::unique_ptr<DcmItem>> result;
    if (seg == nullptr)
      return result;

    const auto *groupImage = seg->GetGroupImage(layer);
    if (groupImage == nullptr)
      return result;

    const auto relations = mitk::SegSourceImageRelationRule::GetSourceImageRelations(seg);
    if (relations.empty())
      return result;

    // dcmqi treats dcmDatasets[0] as the identity anchor: importHierarchy
    // pulls Patient / Study / FrameOfReferenceUID off it, and the SEG's
    // top-level ReferencedSeriesSequence uses its SeriesInstanceUID.
    // Subsequent items only need to carry SOPInstance / SOPClass / IPP so
    // the slice mapping resolves. dcmqi today emits one
    // ReferencedSeriesSequence item using the first dataset's series UID,
    // so a multi-source MITK seg lands as one series on the wire (known
    // dcmqi limitation).
    bool isFirst = true;
    for (const auto &relation : relations)
    {
      if (relation.instanceUIDsPerSlice.IsNull() || relation.classUIDsPerSlice.IsNull())
        continue;

      const auto slices = relation.instanceUIDsPerSlice->GetAvailableSlices(0);
      for (const auto slice : slices)
      {
        const auto sopInstance = relation.instanceUIDsPerSlice->GetValue(0, slice);
        if (sopInstance.empty())
          continue;
        const auto sopClass = relation.classUIDsPerSlice->GetValue(0, slice);
        const auto ipp = FormatIPPForSlice(groupImage, slice);
        if (ipp.empty())
          continue;

        auto item = std::make_unique<DcmItem>();
        item->putAndInsertString(DCM_SOPInstanceUID, sopInstance.c_str());
        item->putAndInsertString(DCM_SOPClassUID, sopClass.c_str());
        item->putAndInsertString(DCM_ImagePositionPatient, ipp.c_str());

        if (isFirst)
        {
          item->putAndInsertString(DCM_SeriesInstanceUID, relation.sourceSeriesInstanceUID.c_str());
          StampSegIdentityOnSourceItem(seg, *item);
          StampImageOrientationOnSourceItem(groupImage, *item);
          isFirst = false;
        }

        result.push_back(std::move(item));
      }
    }

    return result;
  }

  // Build a synthetic per-slice source item set when the seg has no
  // SegSourceImageRelationRule connection to draw from. Used by the
  // writer's synthetic mode as a safety net for producers that did not
  // attach a real source; strict mode throws instead.
  //
  // Rule:
  //  - FrameOfReferenceUID is shared with the seg (truthful: the synthetic
  //    source lives in the same spatial frame the seg does).
  //  - SeriesInstanceUID is freshly minted (distinct from the seg's own
  //    series) so the SEG's top-level ReferencedSeriesSequence does not
  //    collide with the SEG's own series identity.
  //  - SOPInstanceUID is freshly minted per slice.
  //  - SOPClassUID is "Secondary Capture Image Storage"
  //    (1.2.840.10008.5.1.4.1.1.7) — honest "synthetic, non-primary
  //    modality" semantics rather than impersonating a real modality.
  //  - IPP / IOP come from the seg's own per-frame geometry, matching
  //    the property-driven path so dcmqi resolves the slice mapping
  //    identically.
  //  - Patient / Study identity are stamped from the seg by
  //    StampSegIdentityOnSourceItem.
  //
  // UID minting routes through DICOMSegmentationPropertyHelper::
  // MintSyntheticUID so a future MITK-rooted "synth" subnamespace
  // lands in one place.
  std::vector<std::unique_ptr<DcmItem>>
  BuildSyntheticSourceItems(const mitk::MultiLabelSegmentation *seg, unsigned int layer)
  {
    std::vector<std::unique_ptr<DcmItem>> result;
    if (seg == nullptr)
      return result;

    const auto *groupImage = seg->GetGroupImage(layer);
    if (groupImage == nullptr)
      return result;

    const auto *slicedGeometry = groupImage->GetSlicedGeometry();
    if (slicedGeometry == nullptr)
      return result;
    const unsigned int sliceCount = slicedGeometry->GetSlices();
    if (sliceCount == 0)
      return result;

    constexpr const char *SECONDARY_CAPTURE_SOP_CLASS = "1.2.840.10008.5.1.4.1.1.7";
    const std::string syntheticSeriesUID =
      mitk::DICOMSegmentationPropertyHelper::MintSyntheticUID("source-series");

    bool isFirst = true;
    for (unsigned int slice = 0; slice < sliceCount; ++slice)
    {
      const auto ipp = FormatIPPForSlice(groupImage, slice);
      if (ipp.empty())
        continue;

      auto item = std::make_unique<DcmItem>();
      item->putAndInsertString(DCM_SOPInstanceUID,
        mitk::DICOMSegmentationPropertyHelper::MintSyntheticUID("source-instance").c_str());
      item->putAndInsertString(DCM_SOPClassUID, SECONDARY_CAPTURE_SOP_CLASS);
      item->putAndInsertString(DCM_ImagePositionPatient, ipp.c_str());

      if (isFirst)
      {
        item->putAndInsertString(DCM_SeriesInstanceUID, syntheticSeriesUID.c_str());
        StampSegIdentityOnSourceItem(seg, *item);
        StampImageOrientationOnSourceItem(groupImage, *item);
        isFirst = false;
      }

      result.push_back(std::move(item));
    }

    return result;
  }
}

// us
#include <usGetModuleContext.h>
#include <usModuleContext.h>

namespace mitk
{
  DICOMSegmentationIO::DICOMSegmentationIO()
    : AbstractFileIO(MultiLabelSegmentation::GetStaticNameOfClass(),
      mitk::MitkDICOMSEGIOMimeTypes::DICOMSEG_MIMETYPE_NAME(),
      "DICOM Segmentation")
  {
    AbstractFileWriter::SetRanking(10);
    AbstractFileReader::SetRanking(10);

    // The Options-as-vector-of-strings idiom encodes the available choices
    // in declaration order; the first entry is the default. Strict / binary
    // are placed first so the defaults are "synthesise nothing, emit the
    // legacy binary Segmentation Storage SEG (1.2.840.10008.5.1.4.1.1.66.4)".
    // Binary is the default because the Sup 243 labelmap SOP class
    // (1.2.840.10008.5.1.4.1.1.66.7) is too recent for much of the installed
    // base of viewers, PACS, and validators; defaulting to labelmap would
    // frequently be mis-reported as MITK producing invalid DICOM.
    Options writerOptions;
    writerOptions[OPTION_SYNTHESIS_MODE] = std::vector<std::string>{
      OPTION_SYNTHESIS_MODE_STRICT, OPTION_SYNTHESIS_MODE_SYNTHETIC};
    writerOptions[OPTION_ENCODING] = std::vector<std::string>{
      OPTION_ENCODING_BINARY, OPTION_ENCODING_LABELMAP};
    this->AbstractFileWriter::SetDefaultOptions(writerOptions);

    this->RegisterService();
  }

  IFileIO::ConfidenceLevel DICOMSegmentationIO::GetWriterConfidenceLevel() const
  {
    if (AbstractFileIO::GetWriterConfidenceLevel() == Unsupported)
      return Unsupported;

    const auto *input = dynamic_cast<const MultiLabelSegmentation *>(this->GetInput());
    if (input == nullptr)
      return Unsupported;

    if (input->GetDimension() != 3)
    {
      MITK_INFO << "DICOM segmentation writer is tested only with 3D images, sorry.";
      return Unsupported;
    }

    // Confidence is independent of writer options. IOUtil discovers a
    // writer through this method *before* it has a chance to apply the
    // caller's chosen options on the selected writer (writer selection
    // happens first, options are set afterwards), so reading options
    // here yields the defaults and not the caller's intent. The actual
    // strict-mode / synthetic-mode policy is enforced inside Write,
    // which has access to the configured options and surfaces a
    // mitk::Exception when an incomplete seg meets strict mode.
    return Supported;
  }

  void DICOMSegmentationIO::Write()
  {
    ValidateOutputLocation();

    mitk::LocaleSwitch localeSwitch("C");

    // AbstractFileWriter::GetInput() returns const BaseData*. Synthesis
    // mutates the seg's property list (Complete fills missing identity
    // tags in place) so the writer needs a non-const handle on the
    // caller's seg. const_cast is the standard workaround for this
    // framework limitation; the mutation is confined to Complete().
    // Reviewed exception to the CLAUDE.md const_cast rule.
    //
    // This mutation is PERSISTENT and intended: a synthetic-mode write
    // stamps the minted identity (placeholder Patient/Study tags, minted
    // Study/FoR UIDs, MANUAL algorithm type) onto the caller's live seg,
    // mirroring the mint-at-construction model where the seg owns its
    // identity. It keeps a subsequent save stable (same UIDs) and is the
    // accepted contract; callers that need the in-memory seg left untouched
    // must synthesise on a copy themselves.
    const auto *constInput = dynamic_cast<const MultiLabelSegmentation *>(this->GetInput());
    if (constInput == nullptr)
      mitkThrow() << "Cannot write non-MultiLabelSegmentation data via DICOM SEG.";
    auto *input = const_cast<MultiLabelSegmentation *>(constInput);

    if (0 == input->GetNumberOfGroups())
      mitkThrow() << "Cannot write the segmentation: it has no groups.";

    // A stream takes one file, and each group is a file of its own.
    if (nullptr != this->GetOutputStream() && input->GetNumberOfGroups() > 1)
    {
      mitkThrow() << "Cannot write a DICOM SEG of " << input->GetNumberOfGroups()
                  << " groups to a stream: each group is written to a file of its own. Write to a file path instead.";
    }

    const std::string synthesisMode = this->GetWriterChoiceOption(OPTION_SYNTHESIS_MODE);
    const std::string encoding = this->GetWriterChoiceOption(OPTION_ENCODING);

    const bool isSynthetic = (synthesisMode == OPTION_SYNTHESIS_MODE_SYNTHETIC);

    CheckWritableLabels(*input);
    CheckWritableSourceRelations(*input);
    CheckWritableIdentity(*input);

    // Synthesis runs once before the per-group loop. The alternative
    // (per-group) would invite divergence across groups when the
    // synthesised top-level identity tags are minted with random UIDs.
    // Complete ends with `return Validate(seg)`, so in synthetic mode its
    // return value already is the post-synthesis validation result.
    const auto missing = [&]() {
      if (isSynthetic)
      {
        DICOMSegmentationPropertyHelper::CompletionOptions completionOptions;
        completionOptions.synthesizeMissingIdentity = true;
        completionOptions.deriveGeometryFromSegmentation = true;
        return DICOMSegmentationPropertyHelper::Complete(input, completionOptions);
      }
      return DICOMSegmentationPropertyHelper::Validate(input);
    }();
    if (!missing.empty())
    {
      std::ostringstream items;
      for (const auto &m : missing)
        items << "\n  - " << FormatMissingItem(m);

      // Synthesis has already run, so switching modes cannot help. Only the strict-mode
      // refusal is a DICOMSegStrictModeException, which tells callers that a retry in
      // synthetic mode can succeed.
      if (isSynthetic)
        mitkThrow() << "DICOM SEG write failed: synthetic mode cannot fill " << missing.size()
                    << " contract item(s) required to produce a valid SEG. Missing items:" << items.str();

      mitkThrowException(DICOMSegStrictModeException)
        << "DICOM SEG write blocked by strict mode: the segmentation is "
        << "missing " << missing.size() << " contract item(s) required to "
        << "produce a valid SEG. Set the writer option \""
        << OPTION_SYNTHESIS_MODE << "\" to \"" << OPTION_SYNTHESIS_MODE_SYNTHETIC
        << "\" to fill these automatically, or populate them explicitly. "
        << "Missing items:" << items.str();
    }

    const bool wantLabelmap = (encoding == OPTION_ENCODING_LABELMAP);

    // With a stream, LocalFile creates a temporary file and copies it into the stream when it goes
    // out of scope, also after a refusal. Created after the checks above, it leaves the stream
    // untouched when one of them refuses the write.
    LocalFile localFile(this);
    const std::string path = localFile.GetFileName();

    // The first written group's SeriesDate/SeriesTime are reused for the
    // remaining groups (see the per-group write below): dcmqi stamps these
    // Series-level tags from the wall clock on every call, which would make
    // the per-group files of one multi-group seg disagree under their shared
    // SeriesInstanceUID.
    std::string sharedSeriesDate;
    std::string sharedSeriesTime;

    // Multi-group segs are written one file per group below. There is no
    // cross-group rollback: the labels of all groups were checked above, so
    // what can still fail in a later group is ITK, dcmqi or DCMTK, or saving
    // the file, and the files already written for earlier groups then stay
    // on disk. Confined to the multi-group case; a subsequent successful
    // write overwrites them. Kept simple deliberately - a temp-then-rename
    // or cleanup-on-failure scheme is not warranted for these rare failures.
    for (unsigned int layer = 0; layer < input->GetNumberOfGroups(); ++layer)
    {
      std::vector<itkInternalImageType::ConstPointer> segmentations;
      MultiLabelSegmentation::LabelValueVectorType segmentValues;
      std::set<MultiLabelSegmentation::LabelValueType> valuesInImage;
      const auto labelSet = input->GetConstLabelsByValue(GetLabelValuesInSegmentOrder(input, layer));

      try
      {
        auto mitkLayerImage = input->GetGroupImage(layer);

        ImageToItk<itkInputImageType>::Pointer imageToItkFilter = ImageToItk<itkInputImageType>::New();
        imageToItkFilter->SetInput(mitkLayerImage);
        typedef itk::CastImageFilter<itkInputImageType, itkInternalImageType> castItkImageFilterType;
        castItkImageFilterType::Pointer castFilter = castItkImageFilterType::New();
        castFilter->SetInput(imageToItkFilter->GetOutput());
        castFilter->Update();

        itkInternalImageType::Pointer itkLabelImage = castFilter->GetOutput();
        itkLabelImage->DisconnectPipeline();
        valuesInImage = GetValuesWithVoxels(*itkLabelImage);

        for (const auto &label : labelSet)
        {
          itk::ThresholdImageFilter<itkInternalImageType>::Pointer thresholdFilter =
            itk::ThresholdImageFilter<itkInternalImageType>::New();
          thresholdFilter->SetInput(itkLabelImage);
          thresholdFilter->ThresholdOutside(label->GetValue(), label->GetValue());
          thresholdFilter->SetOutsideValue(0);
          thresholdFilter->Update();
          itkInternalImageType::Pointer segmentImage = thresholdFilter->GetOutput();
          segmentImage->DisconnectPipeline();

          segmentations.push_back(segmentImage);
          segmentValues.push_back(label->GetValue());
        }
      }
      catch (const itk::ExceptionObject &e)
      {
        mitkThrow() << "ITK error preparing segment images for DICOM SEG group "
                    << layer << ": " << e.GetDescription();
      }

      dcmqi::JSONSegmentationMetaInformationHandler handler;
      this->BuildMetaInfoHandler(input, static_cast<int>(layer), handler);

      auto sourceItems = BuildSourceItemsFromProperties(input, layer);
      if (sourceItems.empty())
      {
        if (!isSynthetic)
        {
          mitkThrowException(DICOMSegStrictModeException)
            << "DICOM SEG write requires at least one source-image"
            << " reference for group " << layer << ", but the"
            << " segmentation carries no SegSourceImageRelationRule"
            << " connection with usable per-slice SOPInstance UIDs."
            << " Attach a real source via"
            << " LabelSetImageHelper::SetupDerivedSegmentation"
            << " (or SegSourceImageRelationRule::Connect directly),"
            << " or set the writer option \""
            << OPTION_SYNTHESIS_MODE << "\" to \""
            << OPTION_SYNTHESIS_MODE_SYNTHETIC
            << "\" to synthesise a placeholder source series.";
        }

        // Synthetic mode safety net: no real source-image relation is
        // attached, so emit a minimal phantom-source set so dcmqi's
        // dcmDatasets[0] anchor is well-formed. The resulting SEG's
        // ReferencedSeriesSequence points at a synthesised series in
        // the seg's own FoR; downstream tooling that recognises
        // MITK-minted UIDs can treat them as such.
        sourceItems = BuildSyntheticSourceItems(input, layer);
        if (sourceItems.empty())
          mitkThrow() << "DICOM SEG write failed: synthetic mode cannot build source-image"
                      << " references for group " << layer << ", because its group image has no slices.";
      }
      // dcmqi's API takes a raw pointer vector; unique_ptr ownership stays
      // on the stack in sourceItems and outlives the converter call.
      std::vector<DcmItem *> rawSourceItems;
      rawSourceItems.reserve(sourceItems.size());
      for (const auto &item : sourceItems)
        rawSourceItems.push_back(item.get());

      MultiLabelSegmentation::LabelValueVectorType valuesWithVoxels;
      MultiLabelSegmentation::ConstLabelVectorType labelsWithoutVoxels;
      for (const auto &label : labelSet)
      {
        if (valuesInImage.contains(label->GetValue()))
          valuesWithVoxels.push_back(label->GetValue());
        else
          labelsWithoutVoxels.push_back(label);
      }
      std::string list;
      for (const auto &label : labelsWithoutVoxels)
        list += (list.empty() ? "" : ", ") + std::to_string(label->GetValue()) + " (\"" + label->GetName() + "\")";

      // Labels without voxels get no segment from dcmqi, and segment numbers run 1..N over the
      // labels with voxels in ascending value order, so other values become their rank.
      if (!labelsWithoutVoxels.empty())
        MITK_WARN << "DICOM SEG group " << layer << ": " << labelsWithoutVoxels.size()
                  << " label(s) without voxels are not written: " << list << ".";
      if (!valuesWithVoxels.empty() && !AreOneToN(valuesWithVoxels))
        MITK_WARN << "DICOM SEG group " << layer << ": label values will be "
                  << "renumbered to 1..N in ascending order in the written SEG "
                  << "and will not survive a round trip.";

      // Per-layer output path, also used by the log line so the message
      // names the file actually being written. The first group writes the
      // requested path; additional groups insert "_<groupIndex>" before the
      // last dot of the file name, or append it if the file name has none.
      // Every file thus has the form the caller chose; whether an extension
      // is added is IOUtil's decision. A dot in a directory name belongs to
      // the stem. A file name of digits and dots only is taken for a UID,
      // which has no extension; IOUtil adds none to it either, since it takes
      // everything from the first dot for one.
      std::string filePath = path;
      if (layer != 0)
      {
        const auto fileNameStart = path.find_last_of("/\\");
        const auto fileName = fileNameStart == std::string::npos ? path : path.substr(fileNameStart + 1);
        const bool isUID = fileName.find_first_not_of("0123456789.") == std::string::npos;
        const auto extensionStart = path.find_last_of('.');
        const bool hasExtension = !isUID && extensionStart != std::string::npos &&
                                  (fileNameStart == std::string::npos || extensionStart > fileNameStart);
        const auto stemLength = hasExtension ? extensionStart : path.size();
        filePath = path.substr(0, stemLength) + "_" + std::to_string(layer) + path.substr(stemLength);
      }

      MITK_INFO << "Writing DICOM SEG group " << layer << " to " << filePath;
      try
      {
        DICOMSegWriterChecks::CheckSegmentOrder(segmentValues, layer);

        // doDicomValueChecks left at the dcmqi default (true): synthesis is
        // required to produce VR-valid values, enforced by a dedicated unit
        // test. There is no MITK-side dial for this.
        //
        // skipEmptySlices is kept at false (the historic MITK default) so the
        // written SEG encodes every source slice. Letting dcmqi drop empty
        // slices silently changes the on-disk frame layout - in the binary
        // path it trims the written range to the label bounding box, in the
        // labelmap path it drops every empty frame - which is a behavioral
        // change outside the scope of the IO rework. Pinned by a dedicated
        // writer-output regression test.
        dcmqi::Itk2DicomConverter converter;
        std::unique_ptr<DcmDataset> result(converter.itkimage2dcmSegmentation(
          rawSourceItems,
          segmentations,
          handler,
          /*skipEmptySlices=*/false,
          // The segment images come in ascending value order (checked above), so dcmqi's numbering
          // by position already keeps label values 1..N. useLabelIDAsSegmentNumber would add only
          // dcmqi's check that the values with voxels are 1..N, which refuses a label without
          // voxels below one with voxels.
          /*useLabelIDAsSegmentNumber=*/false,
          /*referencesGeometryCheck=*/true,
          /*doDicomValueChecks=*/true,
          /*outputLabelMap=*/wantLabelmap));

        if (result == nullptr)
          mitkThrow() << "dcmqi failed to convert the segmentation to DICOM SEG for group " << layer << ".";

        // dcmqi skips source items whose position falls on no frame without failing, and lists
        // only the instances it placed. A SEG naming no source would misstate its provenance.
        DcmSequenceOfItems *referencedSeries = nullptr;
        if (result->findAndGetSequence(DCM_ReferencedSeriesSequence, referencedSeries).bad() ||
            referencedSeries == nullptr || referencedSeries->card() == 0)
          mitkThrow() << "None of the " << sourceItems.size() << " source-image references of DICOM SEG group "
                      << layer << " lies on a slice of the segmentation, so the SEG would name no source. "
                      << "The source-image relations do not match the segmentation's geometry.";

        // Within one MITK group labels are non-overlapping by construction,
        // so the SEG-level SegmentsOverlap tag is "NO" regardless of
        // encoding (labelmap also forbids overlap by Sup 243).
        if (result->putAndInsertString(DCM_SegmentsOverlap, "NO").bad())
          MITK_WARN << "Unable to set SegmentsOverlap tag.";

        // Override the dataset's SeriesInstanceUID with the seg's own
        // (0020,000E) so the written file matches the in-memory identity.
        // dcmqi mints its own and offers no setter; patching the produced
        // DcmDataset is the upstream-endorsed pattern (mirrors the
        // SegmentsOverlap patch above). All per-group files of a multi-group
        // seg share this UID -> one DICOM series (with the aligned
        // SeriesNumber and per-group InstanceNumber set in
        // BuildMetaInfoHandler). Reader-side reassembly of per-group files is
        // tracked separately.
        // GetDICOMPropertyValue reads via GetValueAsString, so it resolves the
        // TemporoSpatialStringProperty that DICOM-tag properties use (plain
        // GetStringProperty would silently miss it). Returns true only for a
        // non-empty value.
        std::string segSeriesUID;
        if (GetDICOMPropertyValue(0x0020, 0x000E, input->GetPropertyList(), segSeriesUID))
        {
          if (result->putAndInsertString(DCM_SeriesInstanceUID, segSeriesUID.c_str()).bad())
            mitkThrow() << "Failed to stamp the segmentation's SeriesInstanceUID onto the "
                        << "written DICOM SEG for group " << layer << ".";

          // The per-group files now share one SeriesInstanceUID, so they must
          // also agree on the Series-level SeriesDate/SeriesTime. dcmqi sets
          // them from the wall clock per call, so capture the first group's
          // values and reuse them for the rest. ContentDate/ContentTime are
          // instance-level and may differ, so they are left untouched.
          if (layer == 0)
          {
            OFString ofSeriesDate;
            OFString ofSeriesTime;
            result->findAndGetOFString(DCM_SeriesDate, ofSeriesDate);
            result->findAndGetOFString(DCM_SeriesTime, ofSeriesTime);
            sharedSeriesDate = ofSeriesDate.c_str();
            sharedSeriesTime = ofSeriesTime.c_str();
          }
          else
          {
            // SeriesDate/SeriesTime are Type 3 (optional), so a failure here
            // leaves a valid file (only the cross-group Series-level timing
            // would be inconsistent); warn rather than abort the write. The
            // identity-critical SeriesInstanceUID put above throws instead.
            if (!sharedSeriesDate.empty() &&
                result->putAndInsertString(DCM_SeriesDate, sharedSeriesDate.c_str()).bad())
              MITK_WARN << "Could not align SeriesDate across DICOM SEG group " << layer << ".";
            if (!sharedSeriesTime.empty() &&
                result->putAndInsertString(DCM_SeriesTime, sharedSeriesTime.c_str()).bad())
              MITK_WARN << "Could not align SeriesTime across DICOM SEG group " << layer << ".";
          }
        }

        DcmFileFormat dcmFileFormat(result.get());

        const auto saveCond = dcmFileFormat.saveFile(filePath.c_str(), EXS_LittleEndianExplicit);
        if (saveCond.bad())
          mitkThrow() << "Failed to write DICOM SEG group " << layer
                      << " to " << filePath << ": " << saveCond.text();
      }
      // mitk::Exception derives from std::exception. Catching it first and
      // rethrowing preserves the exception type for callers that route on
      // mitk::Exception specifically; only genuine non-MITK exceptions
      // (dcmqi / DCMTK / std) get wrapped into a uniform mitkThrow below.
      catch (const mitk::Exception &)
      {
        throw;
      }
      catch (const std::exception &e)
      {
        mitkThrow() << "Error while writing DICOM SEG group " << layer
                    << ": " << e.what();
      }
      catch (...)
      {
        // dcmqi reports some failures, e.g. a value DCMTK's checks reject, by throwing an int.
        mitkThrow() << "dcmqi failed to write DICOM SEG group " << layer << " to " << filePath
                    << "; its console output names the cause.";
      }
    }
  }

  IFileIO::ConfidenceLevel DICOMSegmentationIO::GetReaderConfidenceLevel() const
  {
    if (AbstractFileIO::GetReaderConfidenceLevel() == Unsupported)
      return Unsupported;

    const std::string fileName = this->GetLocalFileName();

    DcmFileFormat dcmFileFormat;
    OFCondition status = dcmFileFormat.loadFile(fileName.c_str());

    if (status.bad())
      return Unsupported;

    OFString modality;
    if (dcmFileFormat.getDataset()->findAndGetOFString(DCM_Modality, modality).good())
    {
      if (modality.compare("SEG") == 0)
        return Supported;
      else
        return Unsupported;
    }
    return Unsupported;
  }

  std::vector<BaseData::Pointer> DICOMSegmentationIO::DoRead()
  {
    mitk::LocaleSwitch localeSwitch("C");

    MultiLabelSegmentation::Pointer labelSetImage;

    const std::string path = this->GetLocalFileName();

    MITK_INFO << "loading " << path << std::endl;

    if (path.empty())
      mitkThrow() << "The DICOM SEG reader was given no file to read.";

    try
    {
      // Get the dcm data set from file path
      DcmFileFormat dcmFileFormat;
      OFCondition status = dcmFileFormat.loadFile(path.c_str());
      if (status.bad())
        mitkThrow() << "DCMTK cannot read the file: " << status.text();

      DcmDataset *dataSet = dcmFileFormat.getDataset();
      if (dataSet == nullptr)
        mitkThrow() << "DCMTK read no dataset from the file.";

      // FRACTIONAL shares the SOP class with BINARY, and dcmqi dispatches on the SOP class
      // only, so it would pass the fractional values on as if they were label values.
      OFString segmentationType;
      dataSet->findAndGetOFString(DCM_SegmentationType, segmentationType);
      if (segmentationType == "FRACTIONAL")
        mitkThrow() << "FRACTIONAL segmentations are not supported.";

      //=============================== dcmqi part ====================================
      // getConverter() is a SOP-Class-specific factory: UID_SegmentationStorage
      // returns the binary converter, UID_LabelMapSegmentationStorage (Sup 243)
      // returns the labelmap converter. The two paths build the
      // MultiLabelSegmentation differently (per-segment vs single labelmap
      // image), so dispatch happens once here and the helpers diverge from
      // there.
      std::unique_ptr<dcmqi::Dicom2ItkConverterBase> converter(
        dcmqi::Dicom2ItkConverter::getConverter(dataSet));
      if (converter == nullptr)
      {
        OFString sopClassUID;
        dataSet->findAndGetOFString(DCM_SOPClassUID, sopClassUID);
        mitkThrow() << "The SOP class " << sopClassUID << " is no DICOM SEG class the reader supports.";
      }

      std::string metaInfoString;
      auto convertCondition = converter->dcmSegmentation2itkimage(dataSet, metaInfoString, false);
      if (convertCondition.bad())
        mitkThrow() << "dcmqi failed to convert DICOM SEG: "
                    << convertCondition.text();

      dcmqi::JSONSegmentationMetaInformationHandler metaInfo(metaInfoString.c_str());
      metaInfo.read();

      MITK_INFO << "Input " << metaInfo.getJSONOutputAsString();
      //===============================================================================

      if (converter->isLabelmap())
      {
        labelSetImage = this->ReadLabelmapSegmentation(*converter, metaInfo);
      }
      else
      {
        labelSetImage = this->ReadBinarySegmentation(
          *converter, metaInfo, ShouldAssumeOverlappingSegments(*dataSet));
      }

      if (labelSetImage.IsNull())
        mitkThrow() << "No valid segments found in DICOM SEG file.";

      // DICOM SEG carries no opacity. The labels InitializeByLabeledImage made carry the
      // lookup table's alpha, the others the label default, so every label gets the default.
      // This precedes SetAllLabelsVisible, which writes the labels into the lookup table that
      // the mappers render.
      const auto defaultOpacity = Label::New()->GetOpacity();
      for (const auto& label : labelSetImage->GetLabels())
        label->SetOpacity(defaultOpacity);

      labelSetImage->SetAllLabelsVisible(true);

      if (labelSetImage->GetTotalNumberOfLabels() > 0)
      {
        labelSetImage->SetActiveLabel(labelSetImage->GetAllLabelValues().front());
      }

      // Add some general DICOM Segmentation properties
      mitk::IDICOMTagsOfInterest *toiSrv = DICOMIOHelper::GetTagsOfInterestService();
      if (toiSrv == nullptr)
        mitkThrow() << "DICOM tags-of-interest service is not available.";

      auto tagsOfInterest = toiSrv->GetTagsOfInterest();
      DICOMTagPathList tagsOfInterestList;
      for (const auto &tag : tagsOfInterest)
      {
        tagsOfInterestList.push_back(tag.first);
      }

      // The scan reads the local file, which differs from the input location when the
      // input is a stream.
      mitk::DICOMDCMTKTagScanner::Pointer scanner = mitk::DICOMDCMTKTagScanner::New();
      scanner->SetInputFiles({ path });
      scanner->AddTagPaths(tagsOfInterestList);
      scanner->Scan();

      mitk::DICOMDatasetAccessingImageFrameList frames = scanner->GetFrameInfoList();
      if (frames.empty())
        mitkThrow() << "The DICOM tag scanner found no frames in the file.";

      auto findings = DICOMIOHelper::ExtractPathsOfInterest(tagsOfInterestList, frames);
      DICOMIOHelper::SetProperties(labelSetImage, findings);

      // Populate after SetProperties so the per-slice TemporoSpatialString
      // properties this writes (DICOM.0008.2112.[0].0008.1155 and friends)
      // cannot be flattened by the tag-of-interest scanner. Parse from the
      // already-loaded dataset rather than re-reading the file: dcmqi above
      // does not take ownership of dcmFileFormat's dataset and dcmFileFormat
      // outlives this block, so loadDataset avoids a second disk read.
      //
      // Source-image relations are optional provenance (SEG IOD type 1C), so
      // failing to attach them must not fail an otherwise-complete load. The
      // enclosing catch fails the whole read, hence the dedicated guard here
      // (e.g. for DcmSegmentation::loadDataset rejecting a dataset dcmqi
      // already decoded), which degrades to a warning. Mirrors
      // MigrateLegacyReferenceFilesToRelation.
      try
      {
        DcmSegmentation* segDocRaw = nullptr;
        OFCondition loadSegCond = DcmSegmentation::loadDataset(*dataSet, segDocRaw);
        std::unique_ptr<DcmSegmentation> segDoc(segDocRaw);
        if (loadSegCond.bad() || segDoc == nullptr)
          mitkThrow() << "Failed to parse DICOM SEG via DcmSegmentation::loadDataset: "
                      << loadSegCond.text();

        const mitk::Image* groupImage = labelSetImage->GetGroupImage(0);
        const mitk::SlicedGeometry3D* groupGeometry =
          groupImage != nullptr ? groupImage->GetSlicedGeometry() : nullptr;
        const auto frameRefs = CollectPerFrameSourceRefs(*segDoc, groupGeometry);
        const auto seriesToInstances = CollectSourceInstancesBySeries(*dataSet);
        const auto sourceSeriesGroups = GroupPerFrameRefsBySeries(frameRefs, seriesToInstances);
        PopulateSourceImageRelations(*labelSetImage, sourceSeriesGroups);
      }
      catch (const std::exception &e)
      {
        MITK_WARN << "DICOM SEG loaded, but source-image relations could not "
                  << "be populated: " << e.what() << " The segmentation is "
                  << "returned without source-image provenance.";
      }
    }
    catch (mitk::Exception &e)
    {
      // throw; keeps a subclass of mitk::Exception, which mitkReThrow would slice to its static type.
      e.SetDescription("Cannot read the DICOM SEG file \"" + this->GetInputLocation() + "\": " + e.GetDescription());
      throw;
    }
    catch (const std::exception &e)
    {
      mitkThrow() << "Cannot read the DICOM SEG file \"" << this->GetInputLocation() << "\": " << e.what();
    }
    catch (...)
    {
      // dcmqi reports some failures by throwing an int.
      mitkThrow() << "Cannot read the DICOM SEG file \"" << this->GetInputLocation() << "\": dcmqi failed.";
    }

    return { labelSetImage.GetPointer() };
  }

  mitk::MultiLabelSegmentation::Pointer DICOMSegmentationIO::ReadBinarySegmentation(
    dcmqi::Dicom2ItkConverterBase &converter,
    dcmqi::JSONSegmentationMetaInformationHandler &metaInfo,
    bool assumeOverlappingSegments)
  {
    std::vector<itkInternalImageType::Pointer> segItkImages;
    auto image = converter.begin16Bit();
    while (image.IsNotNull())
    {
      segItkImages.emplace_back(image);
      image = converter.next16Bit();
    }

    if (segItkImages.empty())
      mitkThrow() << "DICOM SEG converted successfully but yielded no "
                  << "segment images; cannot construct a MultiLabelSegmentation.";

    MultiLabelSegmentation::Pointer labelSetImage;

    // Get the label information from segment attributes for each itk image
    vector<map<unsigned, dcmqi::SegmentAttributes *>>::const_iterator segmentIter =
      metaInfo.segmentsAttributesMappingList.begin();

    // For each itk image add a layer to the MultiLabelSegmentation output
    for (auto &segItkImage : segItkImages)
    {
      // Get the labeled image and cast it to mitkImage
      typedef itk::CastImageFilter<itkInternalImageType, itkInputImageType> castItkImageFilterType;
      castItkImageFilterType::Pointer castFilter = castItkImageFilterType::New();
      castFilter->SetInput(segItkImage);
      castFilter->Update();

      Image::Pointer segmentImage;
      CastToMitkImage(castFilter->GetOutput(), segmentImage);

      // Get pixel value of the label
      itkInternalImageType::ValueType segValue = 1;
      typedef itk::ImageRegionIterator<const itkInternalImageType> IteratorType;
      // Iterate over the image to find the pixel value of the label
      IteratorType iter(segItkImage, segItkImage->GetLargestPossibleRegion());
      iter.GoToBegin();
      while (!iter.IsAtEnd())
      {
        itkInputImageType::PixelType value = iter.Get();
        if (value != MultiLabelSegmentation::UNLABELED_VALUE)
        {
          segValue = value;
          break;
        }
        ++iter;
      }
      // Get Segment information map
      if (segmentIter == metaInfo.segmentsAttributesMappingList.end())
        mitkThrow() << "Segment metadata list has fewer entries than segment images.";

      const auto &segmentMap = (*segmentIter);
      if (segmentMap.empty())
        mitkThrow() << "Segment metadata entry is empty for segment image.";

      dcmqi::SegmentAttributes *segmentAttribute = segmentMap.begin()->second;
      if (segmentAttribute == nullptr)
        mitkThrow() << "Segment attributes are null for segment image.";

      const OFString labelName = DeriveLabelName(*segmentAttribute);

      float tmp[3] = { 0.0, 0.0, 0.0 };
      if (segmentAttribute->getRecommendedDisplayRGBValue() != nullptr)
      {
        tmp[0] = segmentAttribute->getRecommendedDisplayRGBValue()[0] / 255.0;
        tmp[1] = segmentAttribute->getRecommendedDisplayRGBValue()[1] / 255.0;
        tmp[2] = segmentAttribute->getRecommendedDisplayRGBValue()[2] / 255.0;
      }

      Label::Pointer newLabel = nullptr;
      // If labelSetImage do not exists (first image)
      if (labelSetImage.IsNull())
      {
        // Initialize the labelSetImage with the read image
        labelSetImage = MultiLabelSegmentation::New();
        labelSetImage->InitializeByLabeledImage(segmentImage);
        // Check if the segment image contained labeled pixels. At this point it either contains no (when no labeled pixels where in the image)
        // or one label (as DCMSeg segments only represent one labels). So either generate a new label or used the only existing one.
        newLabel = labelSetImage->GetTotalNumberOfLabels() > 0 ? labelSetImage->GetLabels().front() : Label::New();
        newLabel->SetName(labelName.c_str());
        newLabel->SetColor(Color(tmp));
        newLabel->SetValue(segValue);
      }
      else
      {
        MultiLabelSegmentation::GroupIndexType groupID = 0;
        if (assumeOverlappingSegments)
        {
          // Add a new group because we have to expect every label to be overlapping
          // the label content is directly transferred here.
          groupID = labelSetImage->AddGroup(segmentImage);
        }

        // Add the new label
        newLabel = Label::New();
        newLabel->SetName(labelName.c_str());
        newLabel->SetColor(Color(tmp));
        newLabel->SetValue(segValue);
        newLabel = labelSetImage->AddLabel(newLabel, groupID, false, true);
        if (newLabel.IsNull())
          mitkThrow() << "Cannot add label for segment " << segValue << "; the segmentation holds no free label value.";

        if (!assumeOverlappingSegments)
        {
          //if we know the labels are non overlapping we can put everything in one image
          //the label content has to be transferred, as no new group was added.
          mitk::TransferLabelContent(segmentImage, labelSetImage->GetGroupImage(groupID),
            labelSetImage->GetConstLabelsByValue(labelSetImage->GetLabelValuesByGroup(groupID)),
            mitk::MultiLabelSegmentation::UNLABELED_VALUE, mitk::MultiLabelSegmentation::UNLABELED_VALUE, false, {{segValue,newLabel->GetValue()}});
        }
      }

      // Add some more label properties
      this->SetLabelProperties(newLabel, segmentAttribute);
      ++segmentIter;
    }

    return labelSetImage;
  }

  mitk::MultiLabelSegmentation::Pointer DICOMSegmentationIO::ReadLabelmapSegmentation(
    dcmqi::Dicom2ItkConverterBase &converter,
    dcmqi::JSONSegmentationMetaInformationHandler &metaInfo)
  {
    const Uint8 bytesPerPixel = converter.bytesPerPixel();
    if (bytesPerPixel != 1 && bytesPerPixel != 2)
      mitkThrow() << "Unsupported labelmap pixel size: bytesPerPixel="
                  << static_cast<unsigned>(bytesPerPixel)
                  << " (expected 1 or 2 per dcmqi's Sup 243 converter).";

    // dcmqi's labelmap converter emits exactly one image carrying every
    // segment number as its pixel values. The multi-image guard surfaces
    // a future dcmqi change explicitly instead of silently dropping all
    // but the first image.
    Image::Pointer mitkSegImage;
    int imageCount = 0;
    if (bytesPerPixel == 2)
    {
      auto image = converter.begin16Bit();
      while (image.IsNotNull())
      {
        if (++imageCount > 1)
          mitkThrow() << "Labelmap DICOM SEG converter yielded more than one "
                      << "image; Sup 243 expects exactly one per SEG.";
        typedef itk::CastImageFilter<itkInternalImageType, itkInputImageType> CastFilter;
        auto castFilter = CastFilter::New();
        castFilter->SetInput(image);
        castFilter->Update();
        CastToMitkImage(castFilter->GetOutput(), mitkSegImage);
        image = converter.next16Bit();
      }
    }
    else // bytesPerPixel == 1
    {
      typedef itk::Image<unsigned char, 3> Uint8ImageType;
      auto image = converter.begin8Bit();
      while (image.IsNotNull())
      {
        if (++imageCount > 1)
          mitkThrow() << "Labelmap DICOM SEG converter yielded more than one "
                      << "image; Sup 243 expects exactly one per SEG.";
        typedef itk::CastImageFilter<Uint8ImageType, itkInputImageType> CastFilter;
        auto castFilter = CastFilter::New();
        castFilter->SetInput(image);
        castFilter->Update();
        CastToMitkImage(castFilter->GetOutput(), mitkSegImage);
        image = converter.next8Bit();
      }
    }

    if (imageCount == 0)
      mitkThrow() << "Labelmap DICOM SEG converted successfully but yielded "
                  << "no image; cannot construct a MultiLabelSegmentation.";

    if (metaInfo.segmentsAttributesMappingList.empty())
      mitkThrow() << "Labelmap DICOM SEG yielded no segment attribute entries.";

    // The SEG's Segment Sequence is authoritative for what labels exist;
    // pixel values are content. Sup 243 may declare a Background segment
    // (number 0); MITK treats pixel value 0 as UNLABELED, so background
    // entries are dropped here to avoid colliding with foreground handling.
    const auto &segmentMap = metaInfo.segmentsAttributesMappingList.front();
    std::map<MultiLabelSegmentation::LabelValueType, dcmqi::SegmentAttributes *> attributesByLabelValue;
    for (const auto &segmentEntry : segmentMap)
    {
      dcmqi::SegmentAttributes *segmentAttribute = segmentEntry.second;
      if (segmentAttribute == nullptr)
        continue;
      const auto labelValue =
        static_cast<MultiLabelSegmentation::LabelValueType>(segmentAttribute->getLabelID());
      if (labelValue == MultiLabelSegmentation::UNLABELED_VALUE)
        continue;
      attributesByLabelValue.emplace(labelValue, segmentAttribute);
    }

    // The labelmap image's pixel values are the segment numbers, so
    // InitializeByLabeledImage builds one MITK group with one auto-created
    // Label per distinct value. The labels are then re-driven from metadata
    // below; auto-creation is only used to bind label values to pixel-grid
    // content.
    auto labelSetImage = MultiLabelSegmentation::New();
    labelSetImage->InitializeByLabeledImage(mitkSegImage);

    // Sup 243 requires every non-zero pixel value to be described by a
    // Segment Sequence entry. Mismatch in either direction is a
    // non-conformant SEG and throws, matching the binary branch's
    // hard-failure contract (no silent drops).
    for (const auto labelValue : labelSetImage->GetAllLabelValues())
    {
      if (labelValue == MultiLabelSegmentation::UNLABELED_VALUE)
        continue;
      if (attributesByLabelValue.find(labelValue) == attributesByLabelValue.end())
        mitkThrow() << "Labelmap DICOM SEG contains pixel value "
                    << static_cast<unsigned>(labelValue)
                    << " but no matching Segment Sequence entry; SEG is non-conformant.";
    }

    // Drive label naming, colour and DICOM property metadata from
    // segmentsAttributesMappingList.
    for (const auto &[labelValue, segmentAttribute] : attributesByLabelValue)
    {
      Label *label = labelSetImage->GetLabel(labelValue);
      if (label == nullptr)
        mitkThrow() << "Labelmap DICOM SEG metadata declares segment "
                    << static_cast<unsigned>(labelValue)
                    << " but no pixel with that value is present; SEG is non-conformant.";

      const OFString labelName = DeriveLabelName(*segmentAttribute);
      label->SetName(labelName.c_str());

      if (segmentAttribute->getRecommendedDisplayRGBValue() != nullptr)
      {
        const float rgb[3] = {
          segmentAttribute->getRecommendedDisplayRGBValue()[0] / 255.0f,
          segmentAttribute->getRecommendedDisplayRGBValue()[1] / 255.0f,
          segmentAttribute->getRecommendedDisplayRGBValue()[2] / 255.0f
        };
        label->SetColor(Color(rgb));
      }

      this->SetLabelProperties(label, segmentAttribute);
    }

    // InitializeByLabeledImage adds the labels in the order their values first occur in the
    // voxels. Like the binary branch, the group lists them by segment number.
    MultiLabelSegmentation::LabelVectorType labelsBySegmentNumber;
    for (const auto &entry : attributesByLabelValue)
      labelsBySegmentNumber.push_back(labelSetImage->GetLabel(entry.first));
    labelSetImage->ReplaceGroupLabels(0, labelsBySegmentNumber);

    return labelSetImage;
  }

  void mitk::DICOMSegmentationIO::BuildMetaInfoHandler(const MultiLabelSegmentation *input,
                                                       int layer,
                                                       dcmqi::JSONSegmentationMetaInformationHandler &handler) const
  {
    if (input == nullptr)
      mitkThrow() << "BuildMetaInfoHandler: input must not be nullptr.";
    if (layer < 0 || static_cast<unsigned int>(layer) >= input->GetNumberOfGroups())
      mitkThrow() << "BuildMetaInfoHandler: layer " << layer << " is out of range; the "
                  << "segmentation has " << input->GetNumberOfGroups() << " group(s).";

    const mitk::MultiLabelSegmentation *image = input;

    // 1. Metadata attributes that will be listed in the resulting DICOM SEG object
    std::string contentCreatorName;
    if (!GetDICOMPropertyValue(0x0070, 0x0084, image->GetPropertyList(), contentCreatorName))
      contentCreatorName = "MITK";
    handler.setContentCreatorName(contentCreatorName);

    // Clinical Trial Series Module (carrying 0012,0071 / 0012,0050) and
    // Clinical Trial Subject Module (carrying 0012,0060) are optional in
    // the SEG IOD. Emit each tag only when the corresponding property is
    // present and non-empty. Read via GetDICOMPropertyValue so the
    // TemporoSpatialStringProperty that DICOM-tag properties use is resolved
    // (plain GetStringProperty would silently miss it). If dcmqi still emits
    // the modules with internal defaults despite no setter being called, that
    // is an upstream dcmqi bug to be fixed there - not patched around in MITK.
    std::string clinicalTrailSeriesId;
    if (GetDICOMPropertyValue(0x0012, 0x0071, image->GetPropertyList(), clinicalTrailSeriesId))
      handler.setClinicalTrialSeriesID(clinicalTrailSeriesId);

    std::string clinicalTrialTimePointID;
    if (GetDICOMPropertyValue(0x0012, 0x0050, image->GetPropertyList(), clinicalTrialTimePointID))
      handler.setClinicalTrialTimePointID(clinicalTrialTimePointID);

    std::string clinicalTrialCoordinatingCenterName;
    if (GetDICOMPropertyValue(0x0012, 0x0060, image->GetPropertyList(), clinicalTrialCoordinatingCenterName))
      handler.setClinicalTrialCoordinatingCenterName(clinicalTrialCoordinatingCenterName);

    // Validate requires (0008,103E) in strict mode, and Complete stamps it in synthetic mode. Like
    // Validate, an intentionally empty value counts as present.
    const auto seriesDescription = image->GetConstProperty(GeneratePropertyNameForDICOMTag(0x0008, 0x103E));
    if (seriesDescription.IsNull())
      mitkThrow() << "BuildMetaInfoHandler: the segmentation has no Series Description (0008,103E).";
    handler.setSeriesDescription(seriesDescription->GetValueAsString());

    // All per-group SEG files of one seg form a single DICOM series (shared
    // SeriesInstanceUID stamped at the write loop), so SeriesNumber is
    // constant across groups and InstanceNumber (= group index + 1)
    // distinguishes the instances. The prior "0"+layer / fixed "1" made each
    // group its own series with a colliding InstanceNumber.
    handler.setSeriesNumber("1");
    handler.setInstanceNumber(std::to_string(layer + 1));

    // The segment metadata must pair with the segment images in Write by position.
    auto labelSet = image->GetConstLabelsByValue(GetLabelValuesInSegmentOrder(image, layer));

    unsigned int segmentNumber = 0;

    for (const auto& label : labelSet)
    {
      ++segmentNumber;
      if (label != nullptr)
      {
        auto segmentAttribute = handler.createOrGetSegment(segmentNumber, label->GetValue());

        if (segmentAttribute != nullptr)
        {
          const auto labelDescription = "of label " + std::to_string(label->GetValue());
          segmentAttribute->setSegmentLabel(FitIntoLO(SegmentLabelOf(*label), "Segment Label (0062,0005) " + labelDescription));
          segmentAttribute->setSegmentDescription(label->GetDescription());
          std::string algorithmType = label->GetAlgorithmTypeStr();
          if (algorithmType.empty())
            algorithmType = "MANUAL"; //DICOM always needs a type. If undefined we default to "MANUAL"
          segmentAttribute->setSegmentAlgorithmType(algorithmType);

          // Only emit (0062,0009) when the label actually carries a recorded name. GetAlgorithmName()
          // would otherwise fall back to the bare "MITK Segmentation" prefix and fabricate a name for a
          // segment MITK never generated (e.g. a vendor SEG loaded without an algorithm name).
          // The provenance chain can exceed the LO limit in routine AI-then-correct sessions.
          if (label->HasAlgorithmName())
          {
            segmentAttribute->setSegmentAlgorithmName(
              FitIntoLO(label->GetAlgorithmName(), "Segment Algorithm Name (0062,0009) " + labelDescription));
          }

          // dcmqi takes one anatomic region; the indices of a label's regions can be sparse. A region
          // without a value is incomplete and not written; Label refuses to return one whose value,
          // scheme and meaning are all empty.
          PropertyKeyPath regionPath;
          regionPath.AddAnySelection(LabelPropertyConstants::GetAnatomicRegionPropertyBaseName());
          regionPath.AddElement(LabelPropertyConstants::GetValuePropertySubName());
          const auto regionNames = FindIndexedPropertyNames(label.GetPointer(), regionPath);
          std::string lowestRegionValue;
          if (!regionNames.empty() &&
              label->GetStringProperty(regionNames.begin()->second.c_str(), lowestRegionValue) &&
              !lowestRegionValue.empty())
          { //Anatomic region
            auto anatomicRegion = label->GetAnatomicRegion(regionNames.begin()->first);

            if (!anatomicRegion.GetValue().empty() && !anatomicRegion.GetScheme().empty() && !anatomicRegion.GetMeaning().empty())
            {
              segmentAttribute->setAnatomicRegionSequence(anatomicRegion.GetValue(),
                anatomicRegion.GetScheme(), anatomicRegion.GetMeaning());
            }

            if (anatomicRegion.GetModifierCount() > 0)
            {
              //Anatomic Region Modifier (DCMQI only supports one modifier)
              auto arMod = anatomicRegion.GetModifier(0);

              if (!arMod.GetValue().empty() && !arMod.GetScheme().empty() && !arMod.GetMeaning().empty())
              {
                segmentAttribute->setAnatomicRegionModifierSequence(arMod.GetValue(),
                  arMod.GetScheme(), arMod.GetMeaning());
              }
            }

          }

          { //Segment category
            auto segCat = label->GetSegmentedPropertyCategory();

            if (segCat.has_value() && !segCat->GetValue().empty() && !segCat->GetScheme().empty() && !segCat->GetMeaning().empty())
            {
              segmentAttribute->setSegmentedPropertyCategoryCodeSequence(segCat->GetValue(),
                segCat->GetScheme(), segCat->GetMeaning());
            }
            else
            {
              // SEG IOD requires (0062,0003) (Type 1). Emit an honest "unknown"
              // stand-in rather than blocking the write or claiming specific
              // semantics. The same SCT base code is intentionally reused as
              // the Type fallback below (paired there with an "Unknown"
              // modifier); Category and Type sharing one base code is accepted
              // for the no-real-semantics case.
              segmentAttribute->setSegmentedPropertyCategoryCodeSequence(
                "49755003", "SCT", "Morphologically altered structure");
            }
          }

          {
            auto segType = label->GetSegmentedPropertyType();

            if (HasCompleteSegmentedPropertyType(*label))
            {
              segmentAttribute->setSegmentedPropertyTypeCodeSequence(segType->GetValue(),
                segType->GetScheme(), segType->GetMeaning());
            }
            else
            {
              // SEG IOD requires (0062,000F) (Type 1). Pair the same SCT base
              // as Category with an "Unknown" modifier so the output reads
              // "morphological alteration of unspecified kind" rather than
              // picking a specific morphology. Note: when the label also
              // carries an explicit type modifier, the block below overwrites
              // this "Unknown" stand-in with that user modifier (the user's
              // intent wins), so the fallback modifier here is only the final
              // value when the label has no modifier of its own.
              segmentAttribute->setSegmentedPropertyTypeCodeSequence(
                "49755003", "SCT", STAND_IN_TYPE_MEANING);
              segmentAttribute->setSegmentedPropertyTypeModifierCodeSequence(
                "261665006", "SCT", "Unknown (qualifier value)");
            }

            if (segType.has_value() && segType->GetModifierCount() > 0)
            {
              //Segment Type Modifier (DCMQI only supports one modifier
              auto segTypeMod = segType->GetModifier(0);

              if (!segTypeMod.GetValue().empty() && !segTypeMod.GetScheme().empty() && !segTypeMod.GetMeaning().empty())
              {
                segmentAttribute->setSegmentedPropertyTypeModifierCodeSequence(segTypeMod.GetValue(),
                  segTypeMod.GetScheme(), segTypeMod.GetMeaning());
              }
            }
          }

          Color color = label->GetColor();
          segmentAttribute->setRecommendedDisplayRGBValue(ToEightBit(color[0]), ToEightBit(color[1]), ToEightBit(color[2]));

          if (!label->GetTrackingID().empty())
            segmentAttribute->setTrackingIdentifier(label->GetTrackingID());
          if (!label->GetTrackingUID().empty())
            segmentAttribute->setTrackingUniqueIdentifier(label->GetTrackingUID());
        }
      }
    }
  }

  void mitk::DICOMSegmentationIO::SetLabelProperties(mitk::Label *label, dcmqi::SegmentAttributes *segmentAttribute)
  {
    // Segment Algorithm Type: Type of algorithm used to generate the segment.
    // Only set these when the DICOM source actually carries a value. An absent SegmentAlgorithmType
    // leaves the label Undefined (honest: the source declared no origin); the writer defaults a
    // still-Undefined type to MANUAL at export for DICOM conformance. An absent SegmentAlgorithmName
    // (legitimately so for MANUAL segments, DICOM type 1C) is left unset so GetAlgorithmName() keeps
    // its "MITK Segmentation" fallback rather than storing an empty name.
    const std::string dicomAlgorithmType = segmentAttribute->getSegmentAlgorithmType();
    if (!dicomAlgorithmType.empty())
      label->SetAlgorithmTypeStr(dicomAlgorithmType);

    const std::string dicomAlgorithmName = segmentAttribute->getSegmentAlgorithmName();
    if (!dicomAlgorithmName.empty())
      label->SetAlgorithmName(dicomAlgorithmName);

    const std::string dicomDescription = segmentAttribute->getSegmentDescription();
    if (!dicomDescription.empty())
      label->SetDescription(dicomDescription);

    // Add Segmented Property Category Code Sequence tags
    auto categoryCodeSequence = segmentAttribute->getSegmentedPropertyCategoryCodeSequence();
    if (categoryCodeSequence != nullptr)
    {
      OFString codeValue; // (0008,0100) Code Value
      categoryCodeSequence->getCodeValue(codeValue);
      OFString codeScheme; // (0008,0102) Coding Scheme Designator
      categoryCodeSequence->getCodingSchemeDesignator(codeScheme);
      OFString codeMeaning; // (0008,0104) Code Meaning
      categoryCodeSequence->getCodeMeaning(codeMeaning);

      label->SetSegmentedPropertyCategory(DICOMCodeSequence(codeValue, codeScheme, codeMeaning));
    }

    // Add Segmented Property Type Code Sequence tags
    auto typeCodeSequence = segmentAttribute->getSegmentedPropertyTypeCodeSequence();
    if (typeCodeSequence != nullptr)
    {
      OFString codeValue; // (0008,0100) Code Value
      typeCodeSequence->getCodeValue(codeValue);
      OFString codeScheme; // (0008,0102) Coding Scheme Designator
      typeCodeSequence->getCodingSchemeDesignator(codeScheme);
      OFString codeMeaning; // (0008,0104) Code Meaning
      typeCodeSequence->getCodeMeaning(codeMeaning);

      DICOMCodeSequenceWithModifiers code = DICOMCodeSequenceWithModifiers(codeValue, codeScheme, codeMeaning);

      // Add Segmented Property Type Modifier Code Sequence tags
      auto modifierCodeSequence = segmentAttribute->getSegmentedPropertyTypeModifierCodeSequence();
      if (modifierCodeSequence != nullptr)
      {
        OFString modValue; // (0008,0100) Code Value
        modifierCodeSequence->getCodeValue(modValue);
        OFString modScheme; // (0008,0102) Coding Scheme Designator
        modifierCodeSequence->getCodingSchemeDesignator(modScheme);
        OFString modMeaning; // (0008,0104) Code Meaning
        modifierCodeSequence->getCodeMeaning(modMeaning);
        code.AddModifier(DICOMCodeSequence(modValue, modScheme, modMeaning));
      }

      label->SetSegmentedPropertyType(code);
    }

    // Add Anatomic RegionSequence tags
    auto atomicRegionSequence = segmentAttribute->getAnatomicRegionSequence();
    if (atomicRegionSequence != nullptr)
    {
      OFString codeValue; // (0008,0100) Code Value
      atomicRegionSequence->getCodeValue(codeValue);
      OFString codeScheme; // (0008,0102) Coding Scheme Designator
      atomicRegionSequence->getCodingSchemeDesignator(codeScheme);
      OFString codeMeaning; // (0008,0104) Code Meaning
      atomicRegionSequence->getCodeMeaning(codeMeaning);

      DICOMCodeSequenceWithModifiers code = DICOMCodeSequenceWithModifiers(codeValue, codeScheme, codeMeaning);
      // Add Anatomic Region Modifier Code Sequence tags
      auto modifierCodeSequence = segmentAttribute->getAnatomicRegionModifierSequence();
      if (modifierCodeSequence != nullptr)
      {
        OFString modValue; // (0008,0100) Code Value
        modifierCodeSequence->getCodeValue(modValue);
        OFString modScheme; // (0008,0102) Coding Scheme Designator
        modifierCodeSequence->getCodingSchemeDesignator(modScheme);
        OFString modMeaning; // (0008,0104) Code Meaning
        modifierCodeSequence->getCodeMeaning(modMeaning);
        code.AddModifier(DICOMCodeSequence(modValue, modScheme, modMeaning));
      }

      label->SetAnatomicRegion(code);
    }

    // Only set the tracking property when the source DICOM carried a
    // non-empty value, so HasTrackingID/UID reflects the source truthfully.
    const auto readTrackingID = segmentAttribute->getTrackingIdentifier();
    if (!readTrackingID.empty())
      label->SetTrackingID(readTrackingID);
    const auto readTrackingUID = segmentAttribute->getTrackingUniqueIdentifier();
    if (!readTrackingUID.empty())
      label->SetTrackingUID(readTrackingUID);
  }

  DICOMSegmentationIO *DICOMSegmentationIO::IOClone() const { return new DICOMSegmentationIO(*this); }
} // namespace
