#include "QarchBridge.h"
#include "core/link_parser.h"
#include "core/config_gen.h"
#include "util/json.h"
#include <stdlib.h>
#include <string.h>

int qm_is_subscription(const char *text) {
 if (!text) return 0;
 size_t n = strlen(text) + 1;
 char *url = malloc(n);
 int result = url && qlink_subscription_url(text, url, n);
 free(url);
 return result;
}

char *qm_import(const char *text) {
 QJsonVal *root = qj_obj(), *items = qj_arr();
 QProfile *profiles = NULL;
 int count = 0;
 char error[512] = "";
 if (!text || strlen(text) > 4*1024*1024) {
  qj_obj_set_str(root, "error", "Import is empty or exceeds 4 MB");
 } else {
  qlink_parse_batch(text, "", &profiles, &count, error, sizeof(error));
  for (int i=0; i<count; i++) {
   QProfile *p = &profiles[i];
   QJsonVal *item = qj_obj();
   char *outbound = p->plugin[0] ? NULL : qconfig_build_xray_json(p);
   if (!outbound) outbound = qconfig_build_profile_outbound_json(p);
   char *link = qprofile_export_link(p);
   qj_obj_set_str(item, "name", p->name[0] ? p->name : p->server);
   qj_obj_set_str(item, "host", p->server);
   qj_obj_set_int(item, "port", p->port);
   qj_obj_set_str(item, "proto", qproto_short(p->proto));
   qj_obj_set_str(item, "link", link ? link : (p->custom_json ? p->custom_json : ""));
   qj_obj_set_str(item, "outbound", outbound ? outbound : "");
   qj_obj_set_bool(item, "supported", outbound != NULL);
   qj_arr_add(items, item);
   free(link); free(outbound); qprofile_free(p);
  }
  if (!count) qj_obj_set_str(root, "error", error[0] ? error : "No supported profile found");
 }
 free(profiles);
 qj_obj_set(root, "profiles", items);
 char *result = qj_stringify(root, false);
 qj_free(root);
 return result;
}
void qm_free(char *text) { free(text); }
