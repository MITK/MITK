/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkMAPAlgorithmModel.h>

#include <mitkLog.h>
#include <mitkMAPAlgorithmParameterHelper.h>
#include <mitkProperties.h>
#include <mitkStringProperty.h>
#include <mitkVectorProperty.h>

#include <QLocale>
#include <QStringList>

#include <type_traits>
#include <utility>

namespace
{
  using ParameterType = mitk::MAPAlgorithmParameterHelper::ParameterType;

  /** The model has no editor for array parameters, so it edits only the scalar ones. */
  std::optional<ParameterType> GetEditableParameterType(const map::algorithm::MetaPropertyInfo &info)
  {
    const auto type = mitk::MAPAlgorithmParameterHelper::GetParameterType(info);

    if (type.has_value() && ParameterType::DoubleArray == *type)
    {
      return std::nullopt;
    }

    return type;
  }

  /** The values separated by spaces, each in its shortest form, without group separators. */
  QString ToText(const std::vector<double> &values)
  {
    QLocale locale;
    locale.setNumberOptions(locale.numberOptions() | QLocale::OmitGroupSeparator);

    QStringList texts;

    for (const auto value : values)
    {
      texts.append(locale.toString(value, 'g', QLocale::FloatingPointShortest));
    }

    return texts.join(' ');
  }

  template <typename TProperty>
  typename TProperty::ValueType GetPropertyValueAs(const mitk::BaseProperty &property)
  {
    return dynamic_cast<const TProperty &>(property).GetValue();
  }

  template <typename TProperty, typename TValue>
  mitk::BaseProperty::Pointer CreatePropertyFromVariant(const QVariant &value)
  {
    if constexpr (std::is_integral_v<TValue> && !std::is_same_v<TValue, bool>)
    {
      bool ok = false;

      if constexpr (std::is_signed_v<TValue>)
      {
        const auto number = value.toLongLong(&ok);
        if (!ok || !std::in_range<TValue>(number))
          return nullptr;
        return TProperty::New(static_cast<TValue>(number)).GetPointer();
      }
      else
      {
        const auto number = value.toULongLong(&ok);
        if (!ok || !std::in_range<TValue>(number))
          return nullptr;
        return TProperty::New(static_cast<TValue>(number)).GetPointer();
      }
    }
    else
    {
      if (!value.canConvert<TValue>())
        return nullptr;
      return TProperty::New(value.value<TValue>()).GetPointer();
    }
  }
}

QmitkMAPAlgorithmModel::QmitkMAPAlgorithmModel(QObject *parent) : QAbstractTableModel(parent), m_pMetaInterface(nullptr)
{
}

void QmitkMAPAlgorithmModel::SetAlgorithm(map::algorithm::RegistrationAlgorithmBase *pAlgorithm)
{
  this->SetAlgorithm(dynamic_cast<map::algorithm::facet::MetaPropertyAlgorithmInterface *>(pAlgorithm));
};

void QmitkMAPAlgorithmModel::SetAlgorithm(map::algorithm::facet::MetaPropertyAlgorithmInterface *pMetaInterface)
{
  emit beginResetModel();

  m_pMetaInterface = pMetaInterface;
  this->UpdateMetaProperties();

  emit endResetModel();
};

int QmitkMAPAlgorithmModel::rowCount(const QModelIndex &parent) const
{
  if (parent.isValid())
  {
    return 0;
  }

  return m_MetaProperties.size();
}

int QmitkMAPAlgorithmModel::columnCount(const QModelIndex &parent) const
{
  if (parent.isValid())
    return 0;

  return 2;
}

QVariant QmitkMAPAlgorithmModel::data(const QModelIndex &index, int role) const
{
  if (!index.isValid())
    return QVariant();

  if (!m_pMetaInterface)
  {
    return QVariant();
  }

  QVariant result;

  if (index.row() < static_cast<int>(m_MetaProperties.size()))
  {
    map::algorithm::MetaPropertyInfo *pInfo = m_MetaProperties[index.row()];

    switch (index.column())
    {
      case 0:
        if (Qt::DisplayRole == role && index.row() < static_cast<int>(m_MetaProperties.size()))
        {
          result = QVariant(pInfo->getName().c_str());
        }
        break;
      case 1:
        if (Qt::DisplayRole == role && !pInfo->isReadable())
        {
          result = QVariant("value is not accessible");
        }
        else if (pInfo->isReadable() && (Qt::DisplayRole == role || (Qt::EditRole == role && pInfo->isWritable())))
        { // should also be readable to be sensible editable in the GUI
          result = GetPropertyValue(pInfo, role);
        }
        break;
    }
  }

  return result;
}

Qt::ItemFlags QmitkMAPAlgorithmModel::flags(const QModelIndex &index) const
{
  Qt::ItemFlags flags = QAbstractItemModel::flags(index);

  if (index.row() < static_cast<int>(m_MetaProperties.size()))
  {
    map::algorithm::MetaPropertyInfo *pInfo = m_MetaProperties[index.row()];
    if (index.column() == 1)
    {
      if (index.data(Qt::EditRole).isValid() && pInfo->isWritable())
      {
        flags |= Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable;
      }
    }
  }

  return flags;
}

QVariant QmitkMAPAlgorithmModel::headerData(int section, Qt::Orientation orientation, int role) const
{
  if ((Qt::DisplayRole == role) && (Qt::Horizontal == orientation))
  {
    if (section == 0)
    {
      return QVariant("Property");
    }
    else if (section == 1)
    {
      return QVariant("Value");
    }
  }
  return QVariant();
}

bool QmitkMAPAlgorithmModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
  if (!index.isValid() || (static_cast<int>(m_MetaProperties.size()) <= index.row()) || (1 != index.column()))
  {
    return false;
  }

  if (Qt::EditRole == role)
  {
    map::algorithm::MetaPropertyInfo *pInfo = m_MetaProperties[index.row()];

    bool result = SetPropertyValue(pInfo, value);

    if (result)
    {
      emit beginResetModel();
      this->UpdateMetaProperties();
      emit endResetModel();
    }

    return result;
  }

  return false;
};

void QmitkMAPAlgorithmModel::UpdateMetaProperties() const
{
  if (m_pMetaInterface)
  {
    m_MetaProperties = m_pMetaInterface->getPropertyInfos();
  }
  else
  {
    m_MetaProperties.clear();
  }
}

QVariant QmitkMAPAlgorithmModel::GetPropertyValue(const map::algorithm::MetaPropertyInfo *pInfo, int role) const
{
  if (!m_pMetaInterface)
  {
    return QVariant();
  }

  const auto type = mitk::MAPAlgorithmParameterHelper::GetParameterType(*pInfo);

  if (!type.has_value())
  {
    if (role == Qt::DisplayRole)
    {
      return QVariant(QString("Error. Cannot offer MetaProperty because of unsupported type. Property name: ") +
                      QString::fromStdString(pInfo->getName()) + QString("; type name: ") +
                      QString(pInfo->getTypeName()));
    }

    return QVariant();
  }

  // Arrays are shown but not edited: without an EditRole value, flags() keeps the cell read-only.
  if (ParameterType::DoubleArray == *type && Qt::DisplayRole != role)
  {
    return QVariant();
  }

  mitk::BaseProperty::Pointer value;

  try
  {
    value = mitk::MAPAlgorithmParameterHelper::GetParameterValue(*m_pMetaInterface, *pInfo);
  }
  catch (const mitk::MAPAlgorithmParameterException &)
  {
    if (role == Qt::DisplayRole)
    {
      return QVariant(QString("Error. Cannot unwrap MetaProperty. Name: ") + QString::fromStdString(pInfo->getName()));
    }

    return QVariant();
  }

  // The variant type follows the declared parameter type, not the MITK property, because the
  // delegate chooses its editor by the variant type.
  switch (*type)
  {
    case ParameterType::Bool:
      return QVariant(GetPropertyValueAs<mitk::BoolProperty>(*value));
    case ParameterType::Int:
      return QVariant(GetPropertyValueAs<mitk::IntProperty>(*value));
    case ParameterType::UnsignedInt:
      return QVariant(GetPropertyValueAs<mitk::UIntProperty>(*value));
    case ParameterType::Long:
      return QVariant(qlonglong(GetPropertyValueAs<mitk::IntProperty>(*value)));
    case ParameterType::UnsignedLong:
      return QVariant(qulonglong(GetPropertyValueAs<mitk::UIntProperty>(*value)));
    case ParameterType::Float:
      return QVariant(GetPropertyValueAs<mitk::FloatProperty>(*value));
    case ParameterType::Double:
      return QVariant(GetPropertyValueAs<mitk::DoubleProperty>(*value));
    case ParameterType::String:
      return QVariant(QString::fromStdString(value->GetValueAsString()));
    case ParameterType::DoubleArray:
      return QVariant(ToText(GetPropertyValueAs<mitk::DoubleVectorProperty>(*value)));
    default:
      return QVariant();
  }
};

bool QmitkMAPAlgorithmModel::SetPropertyValue(const map::algorithm::MetaPropertyInfo *pInfo, const QVariant &value)
{
  if (!m_pMetaInterface)
  {
    return false;
  }

  const auto type = GetEditableParameterType(*pInfo);

  if (!type.has_value())
  {
    return false;
  }

  mitk::BaseProperty::Pointer property;

  switch (*type)
  {
    case ParameterType::Bool:
      property = CreatePropertyFromVariant<mitk::BoolProperty, bool>(value);
      break;
    case ParameterType::Int:
      property = CreatePropertyFromVariant<mitk::IntProperty, int>(value);
      break;
    case ParameterType::UnsignedInt:
      property = CreatePropertyFromVariant<mitk::UIntProperty, unsigned int>(value);
      break;
    case ParameterType::Long:
      property = CreatePropertyFromVariant<mitk::IntProperty, int>(value);
      break;
    case ParameterType::UnsignedLong:
      property = CreatePropertyFromVariant<mitk::UIntProperty, unsigned int>(value);
      break;
    case ParameterType::Float:
      property = CreatePropertyFromVariant<mitk::FloatProperty, float>(value);
      break;
    case ParameterType::Double:
      property = CreatePropertyFromVariant<mitk::DoubleProperty, double>(value);
      break;
    case ParameterType::String:
      property = mitk::StringProperty::New(value.toString().toStdString());
      break;
    default:
      break;
  }

  if (property.IsNull())
  {
    return false;
  }

  try
  {
    mitk::MAPAlgorithmParameterHelper::SetParameterValue(*m_pMetaInterface, *pInfo, *property);
  }
  catch (const mitk::MAPAlgorithmParameterException &e)
  {
    MITK_WARN << e.GetDescription();
    return false;
  }

  return true;
};
