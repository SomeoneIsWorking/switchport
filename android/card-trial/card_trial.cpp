#include "switchport/nvn/card_report.h"

#include <jni.h>

#include <string>
#include <string_view>

/// `CardTrial.run`: gives every line of the report to `line(String)`.
extern "C" JNIEXPORT void JNICALL Java_io_github_someoneisworking_cardtrial_CardTrial_run(JNIEnv *env,
                                                                                          jclass /*type*/,
                                                                                          jobject report) {
  const jmethodID line = env->GetMethodID(env->GetObjectClass(report), "line", "(Ljava/lang/String;)V");
  switchport::nvn::report_card([&](std::string_view text) {
    const jstring string = env->NewStringUTF(std::string(text).c_str());
    env->CallVoidMethod(report, line, string);
    env->DeleteLocalRef(string);
  });
}
