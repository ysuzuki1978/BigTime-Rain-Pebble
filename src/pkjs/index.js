// Fetches the forecast for the current location from Open-Meteo (no API key)
// and sends it to the watch: 12 hourly precipitation values and today's
// minimum / maximum temperature. The place name comes from BigDataCloud's
// reverse geocoding (no API key) and is cached until the position moves.

var HOURS = 12;
var LAST_POS_KEY = 'lastPos';
var PLACE_KEY = 'place';
var PLACE_MAX = 19;
var PLACE_REUSE_DEG = 0.02;  // about 2 km

function sendForecast(data, place) {
  var times = data.hourly.time;
  var precip = data.hourly.precipitation;
  var hourStart = Math.floor(Date.now() / 3600000) * 3600;

  var first = 0;
  while (first < times.length && times[first] < hourStart) {
    first++;
  }
  if (first + HOURS > times.length) {
    console.log('forecast does not cover the next ' + HOURS + ' hours');
    return;
  }

  var bytes = [];
  for (var i = 0; i < HOURS; i++) {
    // 0.1 mm units, capped at 25.5 mm/h
    var v = Math.round((precip[first + i] || 0) * 10);
    bytes.push(Math.max(0, Math.min(255, v)));
  }

  Pebble.sendAppMessage({
    START: times[first],
    PRECIP: bytes,
    TEMP_MIN: Math.round(data.daily.temperature_2m_min[0]),
    TEMP_MAX: Math.round(data.daily.temperature_2m_max[0]),
    PLACE: place
  }, function() {
    console.log('forecast sent');
  }, function() {
    console.log('forecast send failed');
  });
}

function fetchForecast(lat, lon, place) {
  var url = 'https://api.open-meteo.com/v1/forecast' +
      '?latitude=' + lat.toFixed(3) + '&longitude=' + lon.toFixed(3) +
      '&hourly=precipitation' +
      '&daily=temperature_2m_max,temperature_2m_min' +
      '&timezone=auto&forecast_days=2&timeformat=unixtime';
  var xhr = new XMLHttpRequest();
  xhr.onload = function() {
    if (xhr.status !== 200) {
      console.log('forecast HTTP ' + xhr.status);
      return;
    }
    try {
      sendForecast(JSON.parse(xhr.responseText), place);
    } catch (e) {
      console.log('forecast parse error: ' + e);
    }
  };
  xhr.onerror = function() {
    console.log('forecast request failed');
  };
  xhr.open('GET', url);
  xhr.send();
}

// The watch font only has A-Z, space, apostrophe and hyphen.
function toWatchText(name) {
  var s = String(name || '');
  if (s.normalize) {
    s = s.normalize('NFD');
  }
  s = s.toUpperCase().replace(/[^A-Z '\-]/g, '').replace(/\s+/g, ' ').trim();
  return s.substring(0, PLACE_MAX).trim();
}

// Calls done(place) exactly once; place is '' when the name is unavailable.
function fetchPlace(lat, lon, done) {
  var cached = null;
  try {
    cached = JSON.parse(localStorage.getItem(PLACE_KEY));
  } catch (e) {
    cached = null;
  }
  if (cached && Math.abs(cached.lat - lat) < PLACE_REUSE_DEG &&
      Math.abs(cached.lon - lon) < PLACE_REUSE_DEG) {
    done(cached.name);
    return;
  }
  var finished = false;
  function finish(name) {
    if (finished) {
      return;
    }
    finished = true;
    done(name);
  }
  var url = 'https://api.bigdatacloud.net/data/reverse-geocode-client' +
      '?latitude=' + lat.toFixed(2) + '&longitude=' + lon.toFixed(2) +
      '&localityLanguage=en';
  var xhr = new XMLHttpRequest();
  xhr.timeout = 10000;
  xhr.onload = function() {
    var name = '';
    if (xhr.status === 200) {
      try {
        var r = JSON.parse(xhr.responseText);
        name = toWatchText(r.city) || toWatchText(r.locality) ||
            toWatchText(r.principalSubdivision);
      } catch (e) {
        console.log('place parse error: ' + e);
      }
    } else {
      console.log('place HTTP ' + xhr.status);
    }
    if (name) {
      localStorage.setItem(PLACE_KEY, JSON.stringify({ lat: lat, lon: lon, name: name }));
    }
    finish(name);
  };
  xhr.onerror = function() {
    console.log('place request failed');
    finish('');
  };
  xhr.ontimeout = function() {
    console.log('place request timed out');
    finish('');
  };
  xhr.open('GET', url);
  xhr.send();
}

function fetchAll(lat, lon) {
  fetchPlace(lat, lon, function(place) {
    fetchForecast(lat, lon, place);
  });
}

function update() {
  navigator.geolocation.getCurrentPosition(function(pos) {
    var p = { lat: pos.coords.latitude, lon: pos.coords.longitude };
    localStorage.setItem(LAST_POS_KEY, JSON.stringify(p));
    fetchAll(p.lat, p.lon);
  }, function(err) {
    console.log('location error: ' + err.message);
    var saved = localStorage.getItem(LAST_POS_KEY);
    if (saved) {
      var p = JSON.parse(saved);
      fetchAll(p.lat, p.lon);
    }
  }, { timeout: 15000, maximumAge: 30 * 60 * 1000 });
}

Pebble.addEventListener('ready', update);
Pebble.addEventListener('appmessage', update);
