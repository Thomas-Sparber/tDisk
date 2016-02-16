var express = require('express');
var app = express();

app.use(express.static(__dirname + '/angular2_herotime'));

app.get('/request/:name', function (req, res) {
    var name = req.params.name;
    console.log('Requested ' + name);
    res.send({
		response: "Antwort: " + name,
		logmessage: "Blabla"
	});
});

app.listen(8080);
