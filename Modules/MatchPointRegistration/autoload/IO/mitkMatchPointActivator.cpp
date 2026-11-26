/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkMAPRegistrationWrapperIO.h>

#include <mitkCoreServices.h>
#include <mitkIPropertyDescriptions.h>
#include <mitkIPropertyPersistence.h>
#include <mitkMatchPointPropertyTags.h>
#include <mitkPropertyKeyPath.h>

#include <usModuleActivator.h>
#include <usModuleContext.h>


namespace mitk {

/*
 * This is the module activator for the "MatchPoint" module.
 */
class MatchPointActivator : public us::ModuleActivator
{
public:

  void Load(us::ModuleContext* ) override
  {
    m_MAPRegistrationWrapperIO = new MAPRegistrationWrapperIO();
    RegisterAlgorithmParameterPersistence();
  }

  void Unload(us::ModuleContext* ) override
  {
    delete m_MAPRegistrationWrapperIO;
  }

private:

  /**
   * The run parameters stored on registrations keep their property type in files. The parameter
   * name is everything after the prefix: MatchPoint parameter names can contain dots and
   * underscores (the multi-resolution algorithms name their levels "Alpha.1"), which an
   * AnyElement of a PropertyKeyPath does not match.
   */
  static void RegisterAlgorithmParameterPersistence()
  {
    const auto prefix = PropertyNameToPropertyKeyPath(Prop_RegAlgParameters);
    const auto nameRegEx = PropertyKeyPathToPropertyRegEx(prefix) + "\\.(.+)";

    auto info = PropertyPersistenceInfo::New();
    info->UseRegEx(nameRegEx, PropertyKeyPathToPersistenceNameTemplate(prefix) + ".$1",
      PropertyKeyPathToPersistenceKeyRegEx(prefix) + "_(.+)", PropertyKeyPathToPersistenceKeyTemplate(prefix) + "_$1");
    info->SetSerializationFunction([](const BaseProperty* property)
      { return ConvertPropertyToSelfContainedJson(property).dump(); });
    info->SetDeserializationFunction([](const std::string& value)
      { return ConvertPropertyFromSelfContainedJson(nlohmann::json::parse(value)); });

    CoreServicePointer<IPropertyPersistence> persistence(CoreServices::GetPropertyPersistence());
    persistence->AddInfo(info);

    CoreServicePointer<IPropertyDescriptions> descriptions(CoreServices::GetPropertyDescriptions());
    descriptions->AddDescriptionRegEx(nameRegEx, "Value of a parameter of the algorithm run that determined the registration.");
  }

  mitk::MAPRegistrationWrapperIO* m_MAPRegistrationWrapperIO;
};
}

US_EXPORT_MODULE_ACTIVATOR(mitk::MatchPointActivator)
