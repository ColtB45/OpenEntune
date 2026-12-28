/* cp-app: small logging helper shared by the CarPlay projection client.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

namespace openentune {
namespace carplay {

void logInit(const char *tag);
void cpLog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void cpLogi(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void cpLogv(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

}  // namespace carplay
}  // namespace openentune
