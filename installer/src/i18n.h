/* Simple catalog loader for installer UI strings.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef WMOS_I18N_H
#define WMOS_I18N_H

int  wmos_i18n_set_language(const char *lang);
const char *wmos_i18n_tr(const char *key);
void wmos_i18n_list_languages(void);

#endif
