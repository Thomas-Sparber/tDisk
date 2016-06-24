module.exports = {

	list: function(callback){
		callback(null, [{ comName: "COM1", name: "COM1" }]);
	},
	
	SerialPort: function(comName){
		this.comName = comName;
		
		this.request = function(request, callback){
			callback(null, "\"Testresponse\"");
		}
	}

};