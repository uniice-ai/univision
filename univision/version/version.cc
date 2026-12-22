#include "univision/version/version.h"

#include <sstream>

#include "univision/version/md5.h"
#include "version_config.h"

const Version& Version::Instance() {
  static const Version instance;
  return instance;
}

std::string Version::PrintText() { return Instance().BuildText(); }

std::string Version::PrintPanel() { return Instance().BuildPanel(); }

const std::string& Version::version() const { return version_; }

const std::string& Version::major_version() const { return major_version_; }

const std::string& Version::minor_version() const { return minor_version_; }

const std::string& Version::patch_version() const { return patch_version_; }

const std::string& Version::base_version() const { return base_version_; }

const std::string& Version::commit_time() const { return commit_time_; }

const std::string& Version::commit_id() const { return commit_id_; }

const std::string& Version::md5() const { return md5_; }

Version::Version()
    : version_(PRODUCT_VERSION_STRING),
      major_version_(PRODUCT_STRINGIFY(PRODUCT_VERSION_MAJOR)),
      minor_version_(PRODUCT_STRINGIFY(PRODUCT_VERSION_MINOR)),
      patch_version_(PRODUCT_STRINGIFY(PRODUCT_VERSION_PATCH)),
      base_version_(PRODUCT_BASE_VERSION),
      commit_time_(PRODUCT_COMMIT_TIME),
      commit_id_(PRODUCT_COMMIT_ID),
      md5_(Md5::CurrentExecutableMd5()) {}

std::string Version::BuildText() const {
  std::ostringstream output;
  output << "version      : " << version_ << '\n'
         << "commit_time  : " << commit_time_ << '\n'
         << "commit       : " << commit_id_ << '\n'
         << "md5          : " << md5_ << '\n';
  return output.str();
}

std::string Version::BuildPanel() const {
  constexpr const char* kBorder =
      "============================================================";
  constexpr const char* kSeparator =
      "------------------------------------------------------------";

  std::ostringstream output;
  output << kBorder << "\n\n"
         << ' ' << PRODUCT_PROJECT_NAME << "\n\n"
         << kSeparator << "\n\n"
         << BuildText() << '\n'
         << kBorder << '\n';
  return output.str();
}
