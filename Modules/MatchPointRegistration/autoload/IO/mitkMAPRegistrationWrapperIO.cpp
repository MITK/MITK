/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <iostream>
#include <fstream>

#include <clocale>

#include <mapRegistration.h>
#include <mapRegistrationFileWriter.h>
#include <mapRegistrationFileReader.h>
#include <mapLazyFileFieldKernelLoader.h>
#include <mapRegistrationManipulator.h>

#include <algorithm>

#include <mitkCoreServices.h>
#include <mitkCustomMimeType.h>
#include <mitkIOMimeTypes.h>
#include <mitkIPropertyPersistence.h>
#include <mitkLocaleSwitch.h>

#include <mitkMAPRegistrationWrapperIO.h>
#include <mitkMAPRegistrationWrapper.h>

namespace mitk
{
  using TagMapType = ::map::core::RegistrationBase::TagMapType;

  /** Helper class that allows to use an functor in multiple combinations of
  * moving and target dimensions on a passed MAPRegistrationWrapper instance.\n
  * DimHelperSub is used DimHelper to iterate in a row of the dimension
  * combination matrix.
  */
  template< unsigned int i, unsigned int j, template < unsigned int,  unsigned int> class TFunctor>
  class DimHelperSub
  {
  public:
    static bool Execute(const mitk::MAPRegistrationWrapper* obj, const map::core::String& data, const TagMapType& tags)
    {
      if (TFunctor<i,j>::Execute(obj, data, tags))
      {
        return true;
      }
      return DimHelperSub<i,j-1,TFunctor>::Execute(obj, data, tags);
    }
  };

  /** Specialized template version of DimSubHelper that indicates the end
  * of the row in the dimension combination matrix, thus does nothing.
  */
  template< unsigned int i, template < unsigned int,  unsigned int> class TFunctor>
  class DimHelperSub<i,1,TFunctor >
  {
  public:
    static bool Execute(const mitk::MAPRegistrationWrapper*, const map::core::String&, const TagMapType&)
    {
      //just unwind. Go to the next "row" with DimHelper
      return false;
    }
  };

  /** Helper class that allows to use an functor in multiple combinations of
  * moving and target dimensions on a passed MAPRegistrationWrapper instance.\n
  * It is helpful if you want to ensure that all combinations are checked/touched
  * (e.g. 3D 3D, 3D 2D, 2D 3D, 2D 2D) without generating a large switch yard.
  * Think of n*m matrix (indicating the possible combinations). DimHelper walks from
  * one row to the next and uses DimHelperSub to iterate in a row.\n
  * For every element of the matrix the functor is executed on the passed object.
  */
  template< unsigned int i,  unsigned int j, template < unsigned int,  unsigned int> class TFunctor>
  class DimHelper{
  public:
    static bool Execute(const mitk::MAPRegistrationWrapper* obj, const map::core::String& data = "", const TagMapType& tags = {})
    {
      if (DimHelperSub<i,j,TFunctor>::Execute(obj, data, tags))
      {
        return true;
      }
      return DimHelper<i-1,j,TFunctor>::Execute(obj, data, tags);
    }
  };

  /** Specialized template version of DimHelper that indicates the end
  * of the dimension combination matrix, thus does nothing.
  */
  template< unsigned int j, template < unsigned int,  unsigned int> class TFunctor>
  class DimHelper<1,j, TFunctor >
  {
  public:
    static bool Execute(const mitk::MAPRegistrationWrapper*, const map::core::String&, const TagMapType&)
    {
      //just unwind. We are done.
      return false;
    }
  };

  /** Functor that checks of the dimension of the registration is supported and can
  * be written.
  */
  template<unsigned int i, unsigned int j>
  class CanWrite
  {
  public:
    static bool Execute(const mitk::MAPRegistrationWrapper* obj, const map::core::String& = "", const TagMapType& = {})
    {
      bool result = false;

      result = dynamic_cast<const map::core::Registration<i,j> *>(obj->GetRegistration()) != nullptr;

      return result;
    }
  };

  /** Functor that writes the registration with additional tags to a file if it has the right dimensionality.
  */
  template<unsigned int i, unsigned int j>
  class WriteReg
  {
  public:
    static bool Execute(const mitk::MAPRegistrationWrapper* obj, const map::core::String& data, const TagMapType& tags)
    {
      const map::core::Registration<i,j>* pReg = dynamic_cast<const map::core::Registration<i,j>*>(obj->GetRegistration());
      if (pReg == nullptr)
      {
        return false;
      }

      typedef map::io::RegistrationFileWriter<i,j> WriterType;
      typename WriterType::Pointer writer = WriterType::New();

      writer->setExpandLazyKernels(false);

      try
      {
        writer->write(pReg, data, tags);
      }
      catch (const itk::ExceptionObject& e)
      {
        std::cout << e.what() << std::endl;
        throw;
      }

      return true;
    }
  };

  namespace
  {
    /**
     * Tags for the wrapper's properties that have a persistence registration; .mapr files keep
     * properties only this way.
     */
    TagMapType GeneratePropertyTags(const MAPRegistrationWrapper* wrapper, const std::string& mimeTypeName)
    {
      TagMapType result;
      CoreServicePointer<IPropertyPersistence> persistence(CoreServices::GetPropertyPersistence());
      const auto& registrationTags = wrapper->GetTags();

      for (const auto& [name, property] : *wrapper->GetPropertyList()->GetMap())
      {
        const auto infos = persistence->GetInfo(name, mimeTypeName, true);
        if (infos.empty())
          continue;

        std::string value = BaseProperty::VALUE_CANNOT_BE_CONVERTED_TO_STRING;
        try
        {
          value = infos.front()->GetSerializationFunction()(property);
        }
        catch (const std::exception& e)
        {
          MITK_ERROR << "Property " << name << " is not stored; it cannot be serialized: " << e.what();
        }

        if (BaseProperty::VALUE_CANNOT_BE_CONVERTED_TO_STRING == value)
          continue;

        const auto key = infos.front()->GetKey();

        // The reader turns such tags into properties, so only registrations from elsewhere, or tags
        // the reader could not deserialize, carry one. Failing the save over it would lose more than
        // the property.
        if (registrationTags.end() != registrationTags.find(key))
        {
          MITK_WARN << "Property " << name << " is not stored; the registration has a tag of its key " << key << ".";
          continue;
        }

        result[key] = value;
      }

      return result;
    }

    /**
     * Turns the tags that match a persistence registration into properties of the wrapper and
     * removes them from the registration.
     */
    void RestorePropertiesFromTags(MAPRegistrationWrapper* wrapper, const std::string& mimeTypeName)
    {
      CoreServicePointer<IPropertyPersistence> persistence(CoreServices::GetPropertyPersistence());
      TagMapType remainingTags;

      for (const auto& [tag, value] : wrapper->GetTags())
      {
        // MatchPoint and MITK read these two from the tags, so they stay tags even where a
        // persistence registration has their key.
        if (::map::tags::AlgorithmUID == tag || ::map::tags::RegistrationUID == tag)
        {
          remainingTags.emplace(tag, value);
          continue;
        }

        const auto infos = persistence->GetInfoByKey(tag);
        auto info = std::find_if(infos.begin(), infos.end(), [&mimeTypeName](const PropertyPersistenceInfo::ConstPointer& candidate)
          { return candidate->GetMimeTypeName() == mimeTypeName; });
        if (infos.end() == info)
        {
          info = std::find_if(infos.begin(), infos.end(), [](const PropertyPersistenceInfo::ConstPointer& candidate)
            { return candidate->GetMimeTypeName() == PropertyPersistenceInfo::ANY_MIMETYPE_NAME(); });
        }

        BaseProperty::Pointer property;
        if (infos.end() != info)
        {
          try
          {
            property = (*info)->GetDeserializationFunction()(value);
          }
          catch (const std::exception& e)
          {
            MITK_WARN << "Tag " << tag << " is kept as tag; it cannot be deserialized: " << e.what();
          }
        }

        if (property.IsNull())
        {
          remainingTags.emplace(tag, value);
          continue;
        }

        wrapper->SetProperty((*info)->GetName(), property);
      }

      // A tag left in place would bring a property removed after loading, e.g. a relation, back
      // at the next save, and would make the writer skip the property while it exists.
      ::map::core::RegistrationBaseManipulator(wrapper->GetRegistration()).setTagValues(remainingTags);
    }
  }

  MAPRegistrationWrapperIO::MAPRegistrationWrapperIO(const MAPRegistrationWrapperIO& other)
    : AbstractFileIO(other)
  {
  }

  MAPRegistrationWrapperIO::MAPRegistrationWrapperIO() : AbstractFileIO(mitk::MAPRegistrationWrapper::GetStaticNameOfClass())
  {
    std::string category = "MatchPoint Registration File";
    CustomMimeType customMimeType;
    customMimeType.SetCategory(category);
    customMimeType.AddExtension("mapr");
    this->AbstractFileIOWriter::SetMimeType(customMimeType);
    this->AbstractFileIOWriter::SetDescription(category);

    customMimeType.AddExtension("mapr.xml");
    customMimeType.AddExtension("MAPR");
    customMimeType.AddExtension("MAPR.XML");
    this->AbstractFileIOReader::SetMimeType(customMimeType);
    this->AbstractFileIOReader::SetDescription(category);

    this->RegisterService();
  }


  void MAPRegistrationWrapperIO::Write()
  {
    bool success = false;
    const BaseData* input = this->GetInput();
    if (input == nullptr)
    {
      mitkThrow() << "Cannot write data. Data pointer is nullptr.";
    }

    const mitk::MAPRegistrationWrapper* wrapper = dynamic_cast<const mitk::MAPRegistrationWrapper*>(input);
    if (wrapper == nullptr)
    {
      mitkThrow() << "Cannot write data. Data pointer is not a Registration wrapper.";
    }

    std::ostream* writeStream = this->GetOutputStream();
    std::string fileName = this->GetOutputLocation();
    if (writeStream)
    {
      fileName = this->GetLocalFileName();
    }

    // Switch the current locale to "C"
    LocaleSwitch localeSwitch("C");

    try
    {
      success = DimHelper<3,3,WriteReg>::Execute(wrapper, fileName,
        GeneratePropertyTags(wrapper, this->AbstractFileIOWriter::GetMimeType()->GetName()));
    }
    catch (const std::exception& e)
    {
      mitkThrow() << e.what();
    }

    if (!success)
    {
      mitkThrow() << "Cannot write registration. Currently only registrations up to 4D are supported.";
    }
  }

  AbstractFileIO::ConfidenceLevel MAPRegistrationWrapperIO::GetWriterConfidenceLevel() const
  {
    const mitk::MAPRegistrationWrapper* regWrapper =  dynamic_cast<const mitk::MAPRegistrationWrapper*>(this->GetInput());

    if (regWrapper == nullptr)
    {
      return IFileWriter::Unsupported;
    }

    // Check if the registration dimension is supported
    if (! DimHelper<3,3,CanWrite>::Execute(regWrapper))
    {
      return IFileWriter::Unsupported;
    };

    return IFileWriter::Supported;
  }

  std::vector<BaseData::Pointer >  MAPRegistrationWrapperIO::DoRead()
  {
    std::vector<BaseData::Pointer > result;

    LocaleSwitch("C");

    std::string fileName = this->GetLocalFileName();
    if ( fileName.empty() )
    {
      mitkThrow() << "Cannot read file. Filename has not been set!";
    }

    /* Remove the following kernel loader provider because in MITK no lazy file loading should be used
    due to conflicts with session loading (end there usage of temporary directories)*/
    map::io::RegistrationFileReader::LoaderStackType::unregisterProvider(map::io::LazyFileFieldKernelLoader<2,2>::getStaticProviderName());
    map::io::RegistrationFileReader::LoaderStackType::unregisterProvider(map::io::LazyFileFieldKernelLoader<3,3>::getStaticProviderName());

    map::io::RegistrationFileReader::Pointer spReader = map::io::RegistrationFileReader::New();
    spReader->setPreferLazyLoading(true);
    map::core::RegistrationBase::Pointer spReg = spReader->read(fileName);
    auto spRegWrapper = mitk::MAPRegistrationWrapper::New(spReg);
    RestorePropertiesFromTags(spRegWrapper, this->AbstractFileIOReader::GetMimeType()->GetName());

    result.push_back(spRegWrapper.GetPointer());
    return result;
  }

  AbstractFileIO::ConfidenceLevel MAPRegistrationWrapperIO::GetReaderConfidenceLevel() const
  {
    AbstractFileIO::ConfidenceLevel result = IFileReader::Unsupported;

    std::string fileName = this->GetLocalFileName();
    std::ifstream in( fileName.c_str() );
    if ( in.good() )
    {
      result = IFileReader::Supported;
    }

    in.close();
    return result;
  }

  MAPRegistrationWrapperIO* MAPRegistrationWrapperIO::IOClone() const
  {
    return new MAPRegistrationWrapperIO(*this);
  }

}
