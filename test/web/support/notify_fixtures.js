// Notifier status shapes for the page tests (test/web/notify_view_test.js, notify_page_test.js): product A has one
// window, no budget, a required recipient and the HTTPS channels; product B four windows, the budget, an optional
// recipient and no channels; both as in a private build (format key and mqttFormats).  statusPublic(): product A as
// in a public build (no format key, no mqttFormats, no format setting).  Key names follow the fixture product
// (fixture/src/notify/notify_product.h).
'use strict';

const KEYS = { enabled: 'notifyEnabled', prefix: 'notifyPrefix', name: 'notifyName', dailyCap: 'notifyDailyCap',
  segments: 'notifySegments', severities: 'notifyLevels', codes: 'notifyCodes', awaitAnswer: 'notifyAnswer',
  recipient: 'notifyRecipient', mqttFormat: 'notifyMqttFormat' };
// The format options of a private build (notify_api page_json from ZteFormat): the zteBridge entry carries its fixed
// order topic.
const MQTT_FORMATS = [['generic', 'Ogólny (<prefix>/notify)'],
  ['zte', 'zteBridge (/internet/mc889/sms/send)', '/internet/mc889/sms/send']];
const ROUTES = { status: '/api/notify', catalog: '/api/notify/catalog', settings: '/api/settings/notify',
  test: '/api/notify/test' };
const CHANNEL_KEYS = { channel: 'notifyChannel', szybkismsToken: 'notifySzybkismsToken',
  szybkismsNumber: 'notifySzybkismsNumber', szybkismsType: 'notifySzybkismsType',
  szybkismsSender: 'notifySzybkismsSender', szybkismsSandbox: 'notifySzybkismsSandbox',
  pushoverToken: 'notifyPushoverToken', pushoverUser: 'notifyPushoverUser', clearSuffix: 'Clear', setSuffix: 'Set' };

// The severity objects with `windows` (more than one window) or `window`.
function severities(many) {
  const one = (window, gatherS, repeatS, dailyCap) => Object.assign({ enabled: true, gatherS, repeatS, dailyCap },
    many ? { windows: [window] } : { window });
  return { critical: one('00:00-24:00', 60, 7200, 10), error: one('07:00-22:00', 300, 28800, 5),
    warning: one('08:00-20:00', 900, 0, 3) };
}

// Product A: the status of a 1-window product with channels, MQTT chosen, the number stored.
function statusA() {
  return {
    page: { windows: 1, budget: false, recipientRequired: true, logEntries: 20, channels: true, keys: KEYS,
      mqttFormats: MQTT_FORMATS, routes: Object.assign({ check: '/api/notify/check' }, ROUTES),
      channelKeys: CHANNEL_KEYS },
    settings: { notifyEnabled: true, notifyPrefix: 'fixture', notifyName: 'Fixture', notifyDailyCap: 15,
      notifySegments: 1, notifyRecipient: 'ops', notifyLevels: severities(false), notifyCodes: {}, notifyAnswer: false,
      notifyMqttFormat: 'generic',
      notifyChannel: 'mqtt', notifySzybkismsTokenSet: true, notifySzybkismsNumberSet: true, notifySzybkismsType: 1,
      notifySzybkismsSender: '', notifySzybkismsSandbox: false, notifyPushoverTokenSet: false,
      notifyPushoverUserSet: false },
    path: { mqttEnabled: true, connected: true, lastAnswer: null, configFault: null, bridgeSilent: false,
      inFlight: false, channel: 'mqtt', gatewayDown: false, backoffUntilMs: null },
    warnings: [], today: { day: 20000, critical: 1, error: 0, warning: 0, total: 1 }, queue: [], log: [],
  };
}

// Product B: the status of a 4-window product with the budget and no channels.
function statusB() {
  return {
    page: { windows: 4, budget: true, recipientRequired: false, logEntries: 50, channels: false, keys: KEYS,
      mqttFormats: MQTT_FORMATS, routes: ROUTES },
    settings: { notifyEnabled: true, notifyPrefix: 'fixture', notifyName: 'Fixture', notifyDailyCap: 15,
      notifySegments: 2, notifyRecipient: '', notifyLevels: severities(true), notifyCodes: { DISK_FULL: { enabled: false,
        severity: 'error' } }, notifyAnswer: true, notifyMqttFormat: 'zte' },
    path: { mqttEnabled: true, connected: false, lastAnswer: null, configFault: null, bridgeSilent: true },
    warnings: [{ code: 'brokerDown' }], today: { day: 20000, critical: 0, error: 0, warning: 0, total: 0 },
    queue: [], log: [],
  };
}

// The catalogue of the fixture: two selectable codes and one not selectable.
function catalog() {
  return [{ code: 'LINK_DOWN', text: 'brak połączenia', source: 'fixture', severity: 'critical', chosen: 'critical',
    enabled: true, selectable: true },
  { code: 'DISK_FULL', text: 'pełny dysk', source: 'fixture', severity: 'warning', chosen: 'error', enabled: false,
    selectable: true },
  { code: 'HIDDEN', text: 'ukryty', source: 'fixture', severity: 'warning', chosen: 'warning', enabled: true,
    selectable: false }];
}

// Product A as in a public build: the page has no format key and no format list, the settings no format value.
function statusPublic() {
  const status = statusA();
  status.page.keys = Object.assign({}, KEYS);
  delete status.page.keys.mqttFormat;
  delete status.page.mqttFormats;
  delete status.settings.notifyMqttFormat;
  return status;
}

module.exports = { statusA, statusB, statusPublic, catalog, KEYS, CHANNEL_KEYS };
