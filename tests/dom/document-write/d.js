log('async d.js writes');
document.write('<p id="never">x<\/p>');
log('async: never=' + !!document.getElementById('never') + ' body=' + !!document.body);
