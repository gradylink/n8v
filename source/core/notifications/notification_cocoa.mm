#include "notification.hpp"

#import <Foundation/Foundation.h>
#import <UserNotifications/UserNotifications.h>

#include <atomic>
#include <cstdio>
#include <deque>
#include <map>
#include <mutex>
#include <string>

namespace n8v::detail {
namespace {

constexpr const char *kPrefix = "n8v.";
NSString *const kCategory = @"n8v";

enum class Permission { Unknown, Granted, Denied };

struct Event {
  std::string identifier;
  bool clicked;
};

std::mutex g_mutex;
std::deque<Event> g_events;
std::atomic<Permission> g_permission{Permission::Unknown};
std::map<std::string, NotificationDone> g_shown;
unsigned long g_counter = 0;

void post(NSString *identifier, bool clicked) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_events.push_back({identifier.UTF8String ?: "", clicked});
}

void finish(const std::string &identifier, bool clicked) {
  const auto found = g_shown.find(identifier);
  if (found == g_shown.end()) return;
  NotificationDone done = std::move(found->second);
  g_shown.erase(found);
  if (done) done(clicked);
}

bool bundled() {
  NSBundle *bundle = NSBundle.mainBundle;
  return bundle.bundleIdentifier.length > 0 && [bundle.bundleURL.pathExtension isEqualToString:@"app"];
}

} // namespace
} // namespace n8v::detail

/** Shows notifications while the app is in front too, and reports clicks and dismissals. */
@interface N8VNotificationDelegate : NSObject <UNUserNotificationCenterDelegate>
@end

@implementation N8VNotificationDelegate
- (void)userNotificationCenter:(UNUserNotificationCenter *)center
       willPresentNotification:(UNNotification *)notification
         withCompletionHandler:(void (^)(UNNotificationPresentationOptions))completionHandler {
  (void)center;
  (void)notification;
  completionHandler(UNNotificationPresentationOptionBanner | UNNotificationPresentationOptionList | UNNotificationPresentationOptionSound);
}
- (void)userNotificationCenter:(UNUserNotificationCenter *)center
  didReceiveNotificationResponse:(UNNotificationResponse *)response
           withCompletionHandler:(void (^)(void))completionHandler {
  (void)center;
  n8v::detail::post(response.notification.request.identifier, [response.actionIdentifier isEqualToString:UNNotificationDefaultActionIdentifier]);
  completionHandler();
}
@end

namespace n8v::detail {
namespace {

UNUserNotificationCenter *center() {
  static UNUserNotificationCenter *center = nil;
  static N8VNotificationDelegate *delegate = nil;
  if (center) return center;
  center = UNUserNotificationCenter.currentNotificationCenter;
  delegate = [N8VNotificationDelegate new];
  center.delegate = delegate;
  UNNotificationCategory *category = [UNNotificationCategory categoryWithIdentifier:kCategory
                                                                            actions:@[]
                                                                  intentIdentifiers:@[]
                                                                            options:UNNotificationCategoryOptionCustomDismissAction];
  [center setNotificationCategories:[NSSet setWithObject:category]];
  [center requestAuthorizationWithOptions:UNAuthorizationOptionAlert | UNAuthorizationOptionSound | UNAuthorizationOptionBadge
                        completionHandler:^(BOOL granted, NSError *error) {
                          g_permission = granted ? Permission::Granted : Permission::Denied;
                          if (!granted)
                            std::fprintf(stderr, "[n8v] notifications: not allowed (%s)\n", error ? error.localizedDescription.UTF8String : "turned off in System Settings");
                        }];
  return center;
}

UNNotificationAttachment *attachmentFor(const std::string &path) {
  if (path.empty()) return nil;
  NSString *source = [NSString stringWithUTF8String:path.c_str()];
  if (!source || ![NSFileManager.defaultManager fileExistsAtPath:source]) return nil;
  NSString *copy = [NSTemporaryDirectory() stringByAppendingPathComponent:[NSString stringWithFormat:@"n8v-%@.%@", NSUUID.UUID.UUIDString, source.pathExtension]];
  if (![NSFileManager.defaultManager copyItemAtPath:source toPath:copy error:nil]) return nil;
  NSError *error = nil;
  UNNotificationAttachment *attachment = [UNNotificationAttachment attachmentWithIdentifier:@"icon" URL:[NSURL fileURLWithPath:copy] options:nil error:&error];
  if (!attachment) {
    std::fprintf(stderr, "[n8v] notifications: can't attach %s (%s)\n", path.c_str(), error.localizedDescription.UTF8String);
    [NSFileManager.defaultManager removeItemAtPath:copy error:nil];
  }
  return attachment;
}

} // namespace

bool platformNotificationsAvailable() {
  if (!bundled()) {
    static bool told = false;
    if (!told) {
      told = true;
      std::fprintf(stderr, "[n8v] notifications: macOS only shows them for an app bundle (.app with a CFBundleIdentifier)\n");
    }
    return false;
  }
  center();
  return g_permission != Permission::Denied;
}

void setPlatformNotificationApp(const std::string &, const std::string &) {}

bool platformNotify(const NotificationRequest &request, NotificationDone done) {
  if (!platformNotificationsAvailable()) return false;
  @autoreleasepool {
    UNMutableNotificationContent *content = [UNMutableNotificationContent new];
    content.title = [NSString stringWithUTF8String:request.title.c_str()] ?: @"";
    content.body = [NSString stringWithUTF8String:request.body.c_str()] ?: @"";
    content.sound = request.silent ? nil : UNNotificationSound.defaultSound;
    content.categoryIdentifier = kCategory;
    if (@available(macOS 12.0, *)) {
      content.interruptionLevel = request.urgency == NotificationUrgency::Low        ? UNNotificationInterruptionLevelPassive
                                  : request.urgency == NotificationUrgency::Critical ? UNNotificationInterruptionLevelTimeSensitive
                                                                                     : UNNotificationInterruptionLevelActive;
    }
    if (UNNotificationAttachment *icon = attachmentFor(request.icon)) content.attachments = @[ icon ];

    const std::string identifier = request.id.empty() ? std::string(kPrefix) + "auto." + std::to_string(++g_counter) : std::string(kPrefix) + "id." + request.id;
    finish(identifier, false);
    g_shown[identifier] = std::move(done);

    NSString *nsIdentifier = [NSString stringWithUTF8String:identifier.c_str()];
    UNNotificationRequest *unRequest = [UNNotificationRequest requestWithIdentifier:nsIdentifier content:content trigger:nil];
    [center() addNotificationRequest:unRequest
               withCompletionHandler:^(NSError *error) {
                 if (!error) return;
                 std::fprintf(stderr, "[n8v] notifications: not shown (%s)\n", error.localizedDescription.UTF8String);
                 post(nsIdentifier, false);
               }];
  }
  return true;
}

void platformCloseNotification(const std::string &id) {
  if (id.empty() || !bundled()) return;
  const std::string identifier = std::string(kPrefix) + "id." + id;
  @autoreleasepool {
    NSArray<NSString *> *identifiers = @[ [NSString stringWithUTF8String:identifier.c_str()] ];
    [center() removePendingNotificationRequestsWithIdentifiers:identifiers];
    [center() removeDeliveredNotificationsWithIdentifiers:identifiers];
  }
  finish(identifier, false);
}

void pollPlatformNotifications() {
  std::deque<Event> events;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    events.swap(g_events);
  }
  for (const Event &event : events) finish(event.identifier, event.clicked);
}

} // namespace n8v::detail
